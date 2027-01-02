module;

// Jolt.h comes first, as Jolt requires; its defines come from the Jolt target (external/CMakeLists.txt). Its sources,
// to check its behaviour for the pinned version: external/jolt/Jolt/.
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/IssueReporting.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorder.h>
#include <Jolt/RegisterTypes.h>

#include <cstdarg>

module aegis.physics;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.world;

namespace aegis::physics
{
namespace
{
// A body's Jolt object layer: its collision layer's index above a low bit that is set when the body moves. Bodies that
// move collide with every body their layers let them; the ones that don't only with those that move.
auto objectLayer(std::uint32_t layer, bool moves) -> JPH::ObjectLayer
{
    return static_cast<JPH::ObjectLayer>(layer << 1 | (moves ? 1u : 0u));
}

auto moves(JPH::ObjectLayer layer) -> bool
{
    return (layer & 1u) != 0;
}

auto collisionLayerOf(JPH::ObjectLayer layer) -> std::uint32_t
{
    return static_cast<std::uint32_t>(layer >> 1);
}

namespace broad_phase_layers
{
constexpr JPH::BroadPhaseLayer NON_MOVING{ 0 };
constexpr JPH::BroadPhaseLayer MOVING{ 1 };
constexpr JPH::uint COUNT{ 2 };
}

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface
{
public:
    [[nodiscard]] auto GetNumBroadPhaseLayers() const -> JPH::uint override { return broad_phase_layers::COUNT; }

    [[nodiscard]] auto GetBroadPhaseLayer(JPH::ObjectLayer layer) const -> JPH::BroadPhaseLayer override
    {
        return moves(layer) ? broad_phase_layers::MOVING : broad_phase_layers::NON_MOVING;
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    [[nodiscard]] auto GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const -> const char* override
    {
        return layer == broad_phase_layers::MOVING ? "Moving" : "NonMoving";
    }
#endif
};

class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
    [[nodiscard]] auto ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhase) const -> bool override
    {
        return moves(layer) || broadPhase == broad_phase_layers::MOVING;
    }
};

class ObjectPairs final : public JPH::ObjectLayerPairFilter
{
public:
    explicit ObjectPairs(const CollisionLayers& layers) :
        m_layers{ layers }
    {
    }

    [[nodiscard]] auto ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const -> bool override
    {
        return (moves(a) || moves(b)) && m_layers.collides(collisionLayerOf(a), collisionLayerOf(b));
    }

private:
    const CollisionLayers& m_layers;
};

// Lets a query meet only the bodies on the mask's collision layers.
class LayerMaskFilter final : public JPH::ObjectLayerFilter
{
public:
    explicit LayerMaskFilter(LayerMask mask) :
        m_mask{ mask }
    {
    }

    [[nodiscard]] auto ShouldCollide(JPH::ObjectLayer layer) const -> bool override { return m_mask.contains(collisionLayerOf(layer)); }

private:
    LayerMask m_mask;
};

void traceJolt(const char* format, ...)
{
    std::array<char, 1024> text{};
    va_list args;
    va_start(args, format);
    std::vsnprintf(text.data(), text.size(), format, args);
    va_end(args);
    log::info("Jolt: {}", text.data());
}

#ifdef JPH_ENABLE_ASSERTS
auto joltAssertFailed(const char* expression, const char* message, const char* file, JPH::uint line) -> bool
{
    log::error("Jolt assert failed at {}:{}: {} {}", file, line, expression, message ? message : "");
    return true; // Break
}
#endif

// Jolt's process-wide state (its allocator hooks, factory and registered types), set up while any physics world exists.
std::mutex g_joltMutex;
std::uint32_t g_joltUsers{ 0 };

struct JoltUser
{
    JoltUser()
    {
        const std::scoped_lock lock{ g_joltMutex };
        if (g_joltUsers++ != 0)
            return;
        JPH::RegisterDefaultAllocator();
        JPH::Trace = traceJolt;
        JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = joltAssertFailed;)
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }

    JoltUser(const JoltUser&) = delete;
    auto operator=(const JoltUser&) -> JoltUser& = delete;

    ~JoltUser()
    {
        const std::scoped_lock lock{ g_joltMutex };
        if (--g_joltUsers != 0)
            return;
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
};

auto toJolt(const math::Float3& v) -> JPH::Vec3
{
    return JPH::Vec3{ v.x, v.y, v.z };
}

auto toJoltPosition(const math::Float3& v) -> JPH::RVec3
{
    return JPH::RVec3{ v.x, v.y, v.z };
}

auto toJolt(const math::Quat& q) -> JPH::Quat
{
    return JPH::Quat{ q.x, q.y, q.z, q.w }.Normalized();
}

auto fromJolt(JPH::RVec3Arg v) -> math::Float3
{
    return math::Float3{ static_cast<float>(v.GetX()), static_cast<float>(v.GetY()), static_cast<float>(v.GetZ()) };
}

auto fromJolt(JPH::QuatArg q) -> math::Quat
{
    return math::Quat::fromXyzw(q.GetX(), q.GetY(), q.GetZ(), q.GetW());
}

// A body's user data is its entity (a character's inner body's too), so queries and contacts name the entity.
auto toUserData(entt::entity entity) -> JPH::uint64
{
    return static_cast<JPH::uint64>(std::to_underlying(entity));
}

auto entityOf(JPH::uint64 userData) -> world::Entity
{
    return world::Entity{ static_cast<entt::entity>(static_cast<std::underlying_type_t<entt::entity>>(userData)) };
}

using EntityKey = std::underlying_type_t<entt::entity>;

auto keyOf(entt::entity entity) -> EntityKey
{
    return std::to_underlying(entity);
}

auto entityOf(EntityKey key) -> world::Entity
{
    return world::Entity{ static_cast<entt::entity>(key) };
}

// Two entities whose bodies touch, the lower ID first.
struct ContactPair
{
    EntityKey a;
    EntityKey b;

    auto operator<=>(const ContactPair&) const = default;

    [[nodiscard]] auto contains(EntityKey entity) const -> bool { return a == entity || b == entity; }
};

// A pair of entities found touching in a step, with where.
struct ContactReport
{
    ContactPair pair;
    math::Float3 point;
    math::Float3 normal; // From a toward b
};

// The report of two entities touching at 'point', with 'normal' pointing from 'first' toward 'second'; none for an
// entity touching itself.
auto makeReport(EntityKey first, EntityKey second, const math::Float3& point, const math::Float3& normal) -> std::optional<ContactReport>
{
    if (first == second)
        return std::nullopt;
    if (first < second)
        return ContactReport{ .pair = { first, second }, .point = point, .normal = normal };
    return ContactReport{ .pair = { second, first }, .point = point, .normal = -normal };
}

// Collects the body pairs that touch during a step. Jolt calls it from its job threads, so it only records, under a
// lock; the system sorts the records and emits the events on the main thread after the step.
class ContactCollector final : public JPH::ContactListener
{
public:
    void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings&) override
    {
        record(body1, body2, manifold);
    }

    void OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings&) override
    {
        record(body1, body2, manifold);
    }

    // A report from outside Jolt's step: a character's contact.
    void add(const ContactReport& report)
    {
        const std::scoped_lock lock{ m_mutex };
        m_reports.push_back(report);
    }

    // The reports since the last call, in the order they came.
    auto take() -> std::vector<ContactReport>
    {
        const std::scoped_lock lock{ m_mutex };
        return std::exchange(m_reports, {});
    }

private:
    void record(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold)
    {
        // The middle of the contact points on both bodies
        auto point = manifold.mBaseOffset;
        if (const auto count = manifold.mRelativeContactPointsOn1.size(); count != 0)
        {
            JPH::Vec3 sum = JPH::Vec3::sZero();
            for (JPH::uint i = 0; i < count; ++i)
                sum += manifold.mRelativeContactPointsOn1[i] + manifold.mRelativeContactPointsOn2[i];
            point += sum / (2.0f * static_cast<float>(count));
        }
        auto report = makeReport(static_cast<EntityKey>(body1.GetUserData()), static_cast<EntityKey>(body2.GetUserData()), fromJolt(point),
            fromJolt(JPH::RVec3{ manifold.mWorldSpaceNormal }));
        if (!report)
            return;
        const std::scoped_lock lock{ m_mutex };
        m_reports.push_back(*report);
    }

    std::mutex m_mutex;
    std::vector<ContactReport> m_reports;
};

// Skips the bodies of one entity: its own body and a character's inner body.
class IgnoreEntityFilter final : public JPH::BodyFilter
{
public:
    explicit IgnoreEntityFilter(world::Entity ignore) :
        m_ignore{ ignore }
    {
    }

    [[nodiscard]] auto ShouldCollideLocked(const JPH::Body& body) const -> bool override
    {
        return !m_ignore || entityOf(body.GetUserData()) != m_ignore;
    }

private:
    world::Entity m_ignore;
};

// Skips sensors, which a character walks through. Jolt lists them among a character's contacts, and once it moved the
// character down to the floor or up a step it takes them for ground.
class SolidBodyFilter final : public JPH::BodyFilter
{
public:
    [[nodiscard]] auto ShouldCollideLocked(const JPH::Body& body) const -> bool override { return !body.IsSensor(); }
};

// Turns Jolt's capsule, whose cylinder runs along its Y axis, to stand along math::worldUp (Z).
auto uprightCapsule() -> JPH::Quat
{
    return JPH::Quat::sRotation(JPH::Vec3::sAxisX(), 0.5f * JPH::JPH_PI);
}

auto byEntity(world::Entity a, world::Entity b) -> bool
{
    return std::to_underlying(a.id()) < std::to_underlying(b.id());
}

// The layers a query's filter asks for, its names looked up in the world's layers.
auto maskOf(const LayerFilter& filter, world::Registry& registry, const CollisionLayers& layers) -> LayerMask
{
    auto mask = filter.mask();
    for (const auto name : filter.names())
    {
        if (const auto layer = layers.index(name))
            mask = mask | LayerMask::of(*layer);
        else
            world::warnOnce(registry, {}, std::format("A physics query names the unknown collision layer '{}', which matches nothing", name));
    }
    return mask;
}

// Half the length of the cylinder between the capsule's caps, as Jolt takes it; not above 0 for one that is too low.
auto cylinderHalfHeight(const Capsule& capsule) -> float
{
    return 0.5f * capsule.height - capsule.radius;
}

// The entities of the bodies a shape overlaps, ordered by entity, each once.
auto overlappingEntities(world::Registry& registry, const JPH::PhysicsSystem& physics, const CollisionLayers& layers, const JPH::Shape& shape,
    JPH::RMat44Arg transform, const OverlapOptions& options) -> std::vector<Entity>
{
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    const LayerMaskFilter layerFilter{ maskOf(options.layers, registry, layers) };
    const IgnoreEntityFilter filter{ options.ignore };
    JPH::CollideShapeSettings settings;
    settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces; // Or it misses a mesh whose triangles face away from its center
    physics.GetNarrowPhaseQuery().CollideShape(&shape, JPH::Vec3::sOne(), transform, settings, JPH::RVec3::sZero(), collector, {}, layerFilter, filter);

    std::vector<Entity> entities;
    entities.reserve(collector.mHits.size());
    const auto& bodyInterface = physics.GetBodyInterface();
    for (const auto& hit : collector.mHits)
        entities.emplace_back(registry, entityOf(bodyInterface.GetUserData(hit.mBodyID2)));
    std::ranges::sort(entities, byEntity);
    const auto [first, last] = std::ranges::unique(entities);
    entities.erase(first, last);
    return entities;
}

// The way of a ray or sweep from its start to its end, or none when it goes nowhere.
auto castPath(const math::Float3& direction, float maxDistance) -> std::optional<JPH::Vec3>
{
    const float directionLength = math::length(direction);
    if (!(directionLength > 0.0f) || !(maxDistance > 0.0f))
        return std::nullopt;
    return toJolt(direction / directionLength * maxDistance);
}

// What the ray hit, or none when the body is gone.
auto rayHit(world::Registry& registry, const JPH::PhysicsSystem& physics, const JPH::RRayCast& ray, const JPH::RayCastResult& result, float maxDistance)
    -> std::optional<RayHit>
{
    const JPH::BodyLockRead lock{ physics.GetBodyLockInterface(), result.mBodyID };
    if (!lock.Succeeded())
        return std::nullopt;
    const auto& body = lock.GetBody();
    const auto point = ray.GetPointOnRay(result.mFraction);
    return RayHit{
        .entity = Entity{ registry, entityOf(body.GetUserData()) },
        .point = fromJolt(point),
        .normal = fromJolt(JPH::RVec3{ body.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point) }),
        .distance = result.mFraction * maxDistance,
    };
}

// The first body the shape meets when moved from 'start' along 'direction'.
auto sweep(world::Registry& registry, const JPH::PhysicsSystem& physics, const CollisionLayers& layers, const JPH::Shape& shape, JPH::RMat44Arg start,
    const math::Float3& direction, const CastOptions& options) -> std::optional<SweepHit>
{
    const float maxDistance = options.maxDistance;
    if (!(maxDistance > 0.0f))
        return std::nullopt;
    // Jolt sweeps at least 1 m, as a sphere moved a few mm passes through a mesh's short edges, and not so far that its
    // floats overflow.
    const float length = std::clamp(maxDistance, 1.0f, MAX_SWEEP_DISTANCE);
    const auto path = castPath(direction, length);
    if (!path)
        return std::nullopt;

    JPH::ShapeCastSettings settings;
    // Meets the back of a mesh's triangles, as a ray does, and a body the shape starts inside even when it moves out of it.
    settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
    // Or Jolt gives the normal of the triangle's side that faces against the direction, not of the side the shape is on.
    settings.mActiveEdgeMode = JPH::EActiveEdgeMode::CollideWithAll;
    settings.mReturnDeepestPoint = true;        // Without it, the normal of a hit at distance 0 can be the sweep's direction
    const auto origin = start.GetTranslation(); // Hits are relative to it, for precision far from the world's origin
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
    const LayerMaskFilter layerFilter{ maskOf(options.layers, registry, layers) };
    const IgnoreEntityFilter filter{ options.ignore };
    physics.GetNarrowPhaseQuery().CastShape(
        JPH::RShapeCast::sFromWorldTransform(&shape, JPH::Vec3::sOne(), start, *path), settings, origin, collector, {}, layerFilter, filter);
    if (!collector.HadHit())
        return std::nullopt;
    const auto& hit = collector.mHit;
    const float distance = hit.mFraction * length;
    if (distance > maxDistance)
        return std::nullopt;

    const JPH::BodyLockRead lock{ physics.GetBodyLockInterface(), hit.mBodyID2 };
    if (!lock.Succeeded())
        return std::nullopt;
    const auto& body = lock.GetBody();
    const auto point = origin + hit.mContactPointOn2;
    // A sphere that starts with its center on a triangle has no side: Jolt gives a fixed axis there, not the triangle's normal.
    const bool startsOnSurface = hit.mFraction == 0.0f && hit.mContactPointOn2.IsNearZero();
    const auto normal = startsOnSurface ? body.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point) : -hit.mPenetrationAxis.Normalized();
    return SweepHit{
        .entity = Entity{ registry, entityOf(body.GetUserData()) },
        .point = fromJolt(point),
        .normal = fromJolt(JPH::RVec3{ normal }),
        .distance = distance,
    };
}

auto toJolt(MotionType type) -> JPH::EMotionType
{
    switch (type)
    {
    case MotionType::Static: return JPH::EMotionType::Static;
    case MotionType::Kinematic: return JPH::EMotionType::Kinematic;
    case MotionType::Dynamic: return JPH::EMotionType::Dynamic;
    }
    return JPH::EMotionType::Static;
}

auto fromJolt(JPH::CharacterVirtual::EGroundState state) -> GroundState
{
    switch (state)
    {
    case JPH::CharacterVirtual::EGroundState::OnGround: return GroundState::OnGround;
    case JPH::CharacterVirtual::EGroundState::OnSteepGround: return GroundState::OnSteepGround;
    case JPH::CharacterVirtual::EGroundState::NotSupported: return GroundState::Unsupported;
    case JPH::CharacterVirtual::EGroundState::InAir: return GroundState::InAir;
    }
    return GroundState::InAir;
}

// The shape Jolt made, or its error.
auto created(const JPH::ShapeSettings::ShapeResult& result) -> std::expected<JPH::ShapeRefC, std::string>
{
    if (result.HasError())
        return std::unexpected{ std::string{ result.GetError().c_str() } };
    return result.Get();
}

// A collision mesh as a Jolt shape in the mesh's own space: its triangles (a MeshShape) or the convex hull of its
// positions (a ConvexShape), or why it can't be made.
auto buildMeshShape(const assets::CollisionMesh& mesh, bool convex) -> std::expected<JPH::ShapeRefC, std::string>
{
    if (convex)
    {
        JPH::Array<JPH::Vec3> points;
        points.reserve(mesh.positions.size());
        for (const auto& position : mesh.positions)
            points.push_back(toJolt(position));
        const JPH::Ref<JPH::ConvexHullShapeSettings> settings = new JPH::ConvexHullShapeSettings{ points };
        return created(settings->Create());
    }

    if (mesh.indices.empty() || mesh.indices.size() % 3 != 0)
        return std::unexpected{ std::format("a triangle mesh needs three indices per triangle, not {} indices", mesh.indices.size()) };
    // Jolt reads the vertices of each triangle before it checks the indices (MeshShapeSettings::Sanitize).
    const auto past = std::ranges::find_if(mesh.indices, [&mesh](std::uint32_t index) { return index >= mesh.positions.size(); });
    if (past != mesh.indices.end())
        return std::unexpected{ std::format("the mesh's index {} is past its {} positions", *past, mesh.positions.size()) };
    JPH::VertexList vertices;
    vertices.reserve(mesh.positions.size());
    for (const auto& position : mesh.positions)
        vertices.push_back(JPH::Float3{ position.x, position.y, position.z });
    JPH::IndexedTriangleList triangles;
    triangles.reserve(mesh.indices.size() / 3);
    for (std::size_t first = 0; first < mesh.indices.size(); first += 3)
        triangles.push_back(JPH::IndexedTriangle{ mesh.indices[first], mesh.indices[first + 1], mesh.indices[first + 2], 0 });
    const JPH::Ref<JPH::MeshShapeSettings> settings = new JPH::MeshShapeSettings{ std::move(vertices), std::move(triangles) };
    return created(settings->Create());
}

// The shapes of the collision meshes the colliders name, each built once per mesh (its asset's slot) and kind. A shape
// is built from what the slot holds when first asked for, so a reloaded mesh changes it only after clear().
class MeshShapes
{
public:
    auto get(const assets::AssetRef<assets::CollisionMesh>& mesh, bool convex) -> std::expected<JPH::ShapeRefC, std::string>
    {
        if (mesh.state() == assets::AssetState::Failed)
            return std::unexpected{ std::format("its collision mesh {} failed to load: {}", mesh.id(), mesh.slot()->message) };
        if (!mesh)
        {
            if (!mesh.id().valid() && !mesh.slot())
                return std::unexpected{ std::string{ "it names no collision mesh" } };
            return std::unexpected{ std::format("its collision mesh {} is not loaded", mesh.id()) };
        }

        const Key key{ mesh.slot().get(), convex };
        if (const auto found = m_shapes.find(key); found != m_shapes.end())
            return found->second.shape;
        auto shape = buildMeshShape(*mesh, convex);
        if (!shape)
            return shape;
        // The entry keeps the slot, so no other slot takes its address while the shape is cached.
        m_shapes.emplace(key, Entry{ .slot = mesh.slot(), .shape = *shape });
        return shape;
    }

    void clear() { m_shapes.clear(); }

private:
    using Key = std::pair<const assets::AssetSlot<assets::CollisionMesh>*, bool>;

    struct Entry
    {
        std::shared_ptr<const assets::AssetSlot<assets::CollisionMesh>> slot;
        JPH::ShapeRefC shape;
    };

    std::map<Key, Entry> m_shapes;
};

// The shape before the entity's scale, centered on the collider's offset, or why it can't be made.
auto unscaledShape(const Collider& collider, MeshShapes& meshShapes) -> std::expected<JPH::ShapeRefC, std::string>
{
    auto rotation = JPH::Quat::sIdentity();
    const auto made = core::match(
        collider.shape,
        [](const BoxShape& box) -> std::expected<JPH::ShapeRefC, std::string> {
            const auto& h = box.halfExtents;
            if (!(h.x > 0.0f && h.y > 0.0f && h.z > 0.0f))
                return std::unexpected{ std::format("a box needs half extents above zero, not ({}, {}, {})", h.x, h.y, h.z) };
            const float convexRadius = std::min({ JPH::cDefaultConvexRadius, h.x, h.y, h.z });
            const JPH::Ref<JPH::BoxShapeSettings> settings = new JPH::BoxShapeSettings{ toJolt(h), convexRadius };
            return created(settings->Create());
        },
        [](const SphereShape& sphere) -> std::expected<JPH::ShapeRefC, std::string> {
            if (!(sphere.radius > 0.0f))
                return std::unexpected{ std::format("a sphere needs a radius above zero, not {}", sphere.radius) };
            const JPH::Ref<JPH::SphereShapeSettings> settings = new JPH::SphereShapeSettings{ sphere.radius };
            return created(settings->Create());
        },
        [&rotation](const CapsuleShape& capsule) -> std::expected<JPH::ShapeRefC, std::string> {
            if (!(capsule.radius > 0.0f && capsule.halfHeight > 0.0f))
                return std::unexpected{
                    std::format("a capsule needs a radius and half height above zero, not {} and {}", capsule.radius, capsule.halfHeight)
                };
            rotation = uprightCapsule();
            const JPH::Ref<JPH::CapsuleShapeSettings> settings = new JPH::CapsuleShapeSettings{ capsule.halfHeight, capsule.radius };
            return created(settings->Create());
        },
        [&meshShapes](const MeshShape& triangles) { return meshShapes.get(triangles.mesh, false); },
        [&meshShapes](const ConvexShape& hull) { return meshShapes.get(hull.mesh, true); });
    if (!made)
        return made;

    const auto offset = toJolt(collider.offset);
    if (offset.IsNearZero() && rotation.IsClose(JPH::Quat::sIdentity()))
        return made;
    const JPH::Ref<JPH::RotatedTranslatedShapeSettings> placed = new JPH::RotatedTranslatedShapeSettings{ offset, rotation, *made };
    return created(placed->Create());
}

// Whether the collider names a collision mesh whose slot is still pending: one that a load fills later, not a reference
// without a slot, which nothing fills.
auto waitsForMesh(const Collider& collider) -> bool
{
    const auto pending = [](const assets::AssetRef<assets::CollisionMesh>& mesh) {
        return mesh.slot() && mesh.state() == assets::AssetState::Pending;
    };
    if (const auto* triangles = std::get_if<MeshShape>(&collider.shape))
        return pending(triangles->mesh);
    if (const auto* hull = std::get_if<ConvexShape>(&collider.shape))
        return pending(hull->mesh);
    return false;
}

// The collider's shape scaled by the entity's global scale (made valid for the shape: a sphere scales uniformly).
auto makeShape(const Collider& collider, const math::Float3& scale, MeshShapes& meshShapes) -> std::expected<JPH::ShapeRefC, std::string>
{
    auto shape = unscaledShape(collider, meshShapes);
    if (!shape)
        return shape;
    const auto joltScale = toJolt(scale);
    if (joltScale.IsClose(JPH::Vec3::sOne()))
        return shape;
    if (joltScale.Abs().ReduceMin() <= 1.0e-6f)
        return std::unexpected{ std::format("the entity's scale ({}, {}, {}) is zero along an axis", scale.x, scale.y, scale.z) };
    const JPH::Ref<JPH::ScaledShapeSettings> scaled = new JPH::ScaledShapeSettings{ *shape, (*shape)->MakeScaleValid(joltScale) };
    const auto result = scaled->Create();
    if (result.HasError())
        return std::unexpected{ std::string{ result.GetError().c_str() } };
    return result.Get();
}

// A character's capsule standing on its origin (the feet) along math::worldUp, or why it can't be made.
auto characterShape(float radius, float height) -> std::expected<JPH::ShapeRefC, std::string>
{
    const float halfCylinder = 0.5f * height - radius;
    if (!(radius > 0.0f && halfCylinder > 0.0f))
        return std::unexpected{ std::format("a character needs a radius above zero and a height above twice its radius, not {} and {}", radius, height) };
    const JPH::Ref<JPH::CapsuleShapeSettings> capsule = new JPH::CapsuleShapeSettings{ halfCylinder, radius };
    const JPH::Ref<JPH::RotatedTranslatedShapeSettings> placed = new JPH::RotatedTranslatedShapeSettings{
        toJolt(math::worldUp * (0.5f * height)), uprightCapsule(), capsule
    };
    const auto result = placed->Create();
    if (result.HasError())
        return std::unexpected{ std::string{ result.GetError().c_str() } };
    return result.Get();
}

// The fields of a RigidBody that take effect while its body plays.
struct LiveFields
{
    float friction{ 0.0f };
    float restitution{ 0.0f };
    float linearDamping{ 0.0f };
    float angularDamping{ 0.0f };
    float gravityFactor{ 0.0f };

    auto operator==(const LiveFields&) const -> bool = default;
};

auto liveFields(const RigidBody& rigidBody) -> LiveFields
{
    return LiveFields{
        .friction = rigidBody.friction,
        .restitution = rigidBody.restitution,
        // Jolt asserts on a negative one
        .linearDamping = std::max(0.0f, rigidBody.linearDamping),
        .angularDamping = std::max(0.0f, rigidBody.angularDamping),
        .gravityFactor = rigidBody.gravityFactor,
    };
}

// The part of a character that ground can hold: contacts in its capsule's bottom half-sphere support it.
auto supportingVolume(float radius) -> JPH::Plane
{
    return JPH::Plane{ toJolt(math::worldUp), -radius };
}

auto nameOf(world::Registry& registry, world::Entity entity) -> std::string
{
    return registry.has<Name>(entity) ? registry.get<Name>(entity).name : std::string{};
}

// The index of the collision layer an entity's component names; Default, with a warning, for an unknown name.
auto layerIndex(const CollisionLayers& layers, world::Registry& registry, world::Entity entity, const std::string& name) -> std::uint32_t
{
    if (const auto index = layers.index(name))
        return *index;
    log::warn("The entity '{}' names the unknown collision layer '{}': it is on {}", nameOf(registry, entity), name, CollisionLayers::DEFAULT_NAME);
    return 0;
}

// Orders entities by their StableIds, so bodies are made in an order that doesn't depend on which entt handles the
// world recycled: a world loaded from a scene and one restored from a save game make them alike. Entities without a
// StableId (destroyed ones too) come first, by handle.
void sortByStableId(world::Registry& registry, std::vector<entt::entity>& entities)
{
    const auto key = [&registry](entt::entity handle) {
        const world::Entity entity{ handle };
        const bool identified = registry.valid(entity) && registry.has<StableId>(entity);
        return std::tuple{ identified, identified ? registry.get<StableId>(entity).value : 0, std::to_underlying(handle) };
    };
    std::ranges::sort(entities, {}, key);
    const auto [first, last] = std::ranges::unique(entities);
    entities.erase(first, last);
}

// Writes a global pose into the entity's Transform, in its parent's space when it has one. Keeps the Transform's scale,
// and its rotation when 'rotation' is none.
void writePose(world::Registry& registry, world::Entity entity, const math::Float3& location, std::optional<math::Quat> rotation)
{
    auto& transform = registry.get<Transform>(entity);
    const auto parent = registry.parent(entity);
    if (!parent)
    {
        transform.location = location;
        if (rotation)
            transform.rotation = *rotation;
        return;
    }
    // Read from the Transforms: the GlobalTransforms are not yet computed at begin (the TransformSystem begins after
    // this system), and a frame behind a script that moved an ancestor
    const auto parentGlobal = world::globalFromTransforms(registry, parent);
    const auto globalRotation = rotation ? *rotation : math::decomposeTRS(world::compose(parentGlobal, transform).matrix).rotation;
    const auto local = world::toLocal(parentGlobal, math::transformMatrix(location, globalRotation, parentGlobal.scale() * transform.scale));
    transform.location = local.location;
    if (rotation)
        transform.rotation = local.rotation;
}

// A call of one of the :forces setters.
struct MotionRequest
{
    // Save games hold the numbers (encodeRequests): a new kind goes last
    enum class Kind : std::uint32_t
    {
        LinearVelocity,
        AngularVelocity,
        Force,
        Torque,
        Impulse,
        ImpulseAt,
    };

    Kind kind;
    math::Float3 value;
    math::Float3 point{ 0.0f }; // Of an ImpulseAt, in world space
};

// A StateRecorder over bytes in memory: one entity's part of the physics state (Collider::physicsState).
class ByteRecorder final : public JPH::StateRecorder
{
public:
    ByteRecorder() = default;

    explicit ByteRecorder(std::string bytes) :
        m_bytes{ std::move(bytes) }
    {
    }

    void WriteBytes(const void* data, std::size_t count) override { m_bytes.append(static_cast<const char*>(data), count); }

    // Past the end it reads zeros and fails.
    void ReadBytes(void* data, std::size_t count) override
    {
        const auto available = std::min(count, m_bytes.size() - m_read);
        std::memcpy(data, m_bytes.data() + m_read, available);
        std::memset(static_cast<char*>(data) + available, 0, count - available);
        m_read += available;
        m_failed = m_failed || available < count;
    }

    [[nodiscard]] auto IsEOF() const -> bool override { return m_failed; }
    [[nodiscard]] auto IsFailed() const -> bool override { return m_failed; }

    // Whether every byte was read, and none past the end
    [[nodiscard]] auto readAll() const -> bool { return !m_failed && m_read == m_bytes.size(); }
    [[nodiscard]] auto bytes() && -> std::string { return std::move(m_bytes); }

private:
    std::string m_bytes;
    std::size_t m_read{ 0 };
    bool m_failed{ false };
};

// The velocity a character's last update left it with after sliding along what it touches. Jolt moves the character by
// it but keeps the velocity it was asked for, so this takes the parts that run into its contacts out again, by the planes
// Jolt's solver uses (CharacterVirtual::DetermineConstraints). Unlike there, ground it can walk on only lifts it: it
// keeps the speed of its walk uphill, or a script that walks on by its last velocity would slow to a stop there. Only
// where the ground runs under a ceiling, and lifting it is no way out, does the ground stop it too.
// 'moved' is how far that update moved it over its ground. When it rose and stands with only steep contacts under it, it
// climbed a step (CharacterVirtual::WalkStairs then puts it on ground, whatever it touches): they are the step's edge, so
// floor and no wall.
auto slidVelocity(const JPH::CharacterVirtual& character, JPH::Vec3Arg moved = JPH::Vec3::sZero()) -> JPH::Vec3
{
    struct ContactPlane
    {
        JPH::Vec3 normal;
        JPH::Vec3 lift; // Where it pushes the character while ground only lifts it, by one along the normal
        float speed;    // The contact's, along the normal
    };
    constexpr float climbed{ 1.0e-3f }; // In meters: one wedged between steep slopes stands too, but doesn't rise
    const auto up = character.GetUp();
    const auto touches = [](const JPH::CharacterContact& contact) { return contact.mHadCollision && !contact.mWasDiscarded && !contact.mIsSensorB; };
    const bool onEdge = character.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround && moved.Dot(up) > climbed &&
                        std::ranges::none_of(character.GetActiveContacts(), [&](const auto& contact) { return touches(contact) && !character.IsSlopeTooSteep(contact.mSurfaceNormal); });
    std::vector<ContactPlane> planes;
    // What gives way first, so the floor has the last word over a box that lands on the character's head
    for (const bool dynamic : { true, false })
    {
        for (const auto& contact : character.GetActiveContacts())
        {
            if (!touches(contact) || (contact.mMotionTypeB == JPH::EMotionType::Dynamic) != dynamic)
                continue;
            const auto addPlane = [&](JPH::Vec3Arg normal, JPH::Vec3Arg lift) {
                planes.push_back({ .normal = normal, .lift = lift, .speed = contact.mLinearVelocity.Dot(normal) });
            };
            const auto normal = contact.mContactNormal;
            const float rise = normal.Dot(up);
            const bool ground = rise > 1.0e-3f;
            const bool steep = character.IsSlopeTooSteep(contact.mSurfaceNormal);
            if (ground && steep && onEdge)
            {
                addPlane(up, up);
                continue;
            }
            addPlane(normal, ground && !steep && !character.IsSlopeTooSteep(normal) ? up / rise : normal);
            // A slope too steep to walk up also stops it like a wall
            if (ground && steep)
            {
                const auto wall = (normal - rise * up).Normalized();
                addPlane(wall, wall);
            }
        }
    }

    constexpr int maxIterations{ 32 }; // Planes at right angles take one, sharp corners more
    constexpr float settled{ 1.0e-4f };
    auto velocity = character.GetLinearVelocity();
    std::vector<float> pushes; // What each plane has added to the velocity, never less than none
    for (const auto direction : { &ContactPlane::lift, &ContactPlane::normal })
    {
        velocity = character.GetLinearVelocity();
        pushes.assign(planes.size(), 0.0f);
        for (int iteration = 0; iteration < maxIterations; ++iteration)
        {
            float largestChange = 0.0f;
            for (const auto& [plane, push] : std::views::zip(planes, pushes))
            {
                const float needed = std::max(0.0f, push + plane.speed - velocity.Dot(plane.normal));
                const float change = needed - push;
                velocity += change * plane.*direction;
                push = needed;
                largestChange = std::max(largestChange, std::abs(change));
            }
            if (largestChange < settled)
                return velocity;
        }
    }
    return velocity; // Between contacts that leave it no way out
}

// Selects one entity's part of the physics state: its body (a character's inner body), and the cached contacts it owns.
// Jolt keys a contact by its bodies' IDs, the lower first; the first body owns it unless it is static, then the second
// does (two static bodies never touch). So each contact is in exactly one part, and a static body's part has none.
class EntityPart final : public JPH::StateRecorderFilter
{
public:
    // 'statics': the IDs of the world's static bodies (BodyID::GetIndexAndSequenceNumber), sorted
    EntityPart(JPH::BodyID body, std::span<const std::uint32_t> statics) :
        m_body{ body },
        m_statics{ statics }
    {
    }

    [[nodiscard]] auto ShouldSaveBody(const JPH::Body& body) const -> bool override { return body.GetID() == m_body; }
    [[nodiscard]] auto ShouldSaveConstraint(const JPH::Constraint&) const -> bool override { return false; }

    [[nodiscard]] auto ShouldSaveContact(const JPH::BodyID& first, const JPH::BodyID& second) const -> bool override
    {
        return (std::ranges::binary_search(m_statics, first.GetIndexAndSequenceNumber()) ? second : first) == m_body;
    }

private:
    JPH::BodyID m_body;
    std::span<const std::uint32_t> m_statics;
};

// Selects nothing: the last part of a restore, which only ends it.
class NoPart final : public JPH::StateRecorderFilter
{
public:
    [[nodiscard]] auto ShouldSaveBody(const JPH::Body&) const -> bool override { return false; }
    [[nodiscard]] auto ShouldSaveConstraint(const JPH::Constraint&) const -> bool override { return false; }
    [[nodiscard]] auto ShouldSaveContact(const JPH::BodyID&, const JPH::BodyID&) const -> bool override { return false; }
};

// The header of a physics state field. Jolt writes its state in its own memory layout, so a state that another version
// or precision of Jolt wrote, or one damaged since, is ignored rather than misread.
struct PhysicsStateHeader
{
    std::uint32_t magic;
    std::uint32_t jolt;     // Jolt's version
    std::uint32_t real;     // sizeof(JPH::Real): single or double precision positions
    std::uint32_t body;     // The body's ID (a character's inner body's): its index and sequence number
    std::uint64_t checksum; // FNV-1a of the state after the header
};

constexpr std::uint32_t PHYSICS_STATE_MAGIC{ 0x53504541 }; // "AEPS"
constexpr std::uint32_t JOLT_VERSION{ JPH_VERSION_MAJOR << 16 | JPH_VERSION_MINOR << 8 | JPH_VERSION_PATCH };

auto fnv1a(std::string_view bytes) -> std::uint64_t
{
    std::uint64_t hash{ 0xcbf29ce484222325ull };
    for (const char byte : bytes)
        hash = (hash ^ static_cast<std::uint8_t>(byte)) * 0x100000001b3ull;
    return hash;
}

constexpr std::string_view BASE64_DIGITS{ "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/" };

auto encodeBase64(std::string_view bytes) -> std::string
{
    std::string text;
    text.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t first = 0; first < bytes.size(); first += 3)
    {
        const auto count = std::min<std::size_t>(3, bytes.size() - first);
        std::uint32_t group{ 0 };
        for (std::size_t i = 0; i < 3; ++i)
            group = group << 8 | (i < count ? static_cast<std::uint8_t>(bytes[first + i]) : 0u);
        for (std::size_t i = 0; i < 4; ++i)
            text.push_back(i <= count ? BASE64_DIGITS[group >> (18 - 6 * i) & 0x3f] : '=');
    }
    return text;
}

auto decodeBase64(std::string_view text) -> std::optional<std::string>
{
    if (text.size() % 4 != 0)
        return std::nullopt;
    std::string bytes;
    bytes.reserve(text.size() / 4 * 3);
    for (std::size_t first = 0; first < text.size(); first += 4)
    {
        std::uint32_t group{ 0 };
        std::size_t padding{ 0 };
        for (std::size_t i = 0; i < 4; ++i)
        {
            const char digit = text[first + i];
            // Padding only in the last two places of the last group
            if (digit == '=' && first + 4 == text.size() && i >= 2)
            {
                ++padding;
                group <<= 6;
                continue;
            }
            const auto value = BASE64_DIGITS.find(digit);
            if (value == std::string_view::npos || padding != 0)
                return std::nullopt;
            group = group << 6 | static_cast<std::uint32_t>(value);
        }
        for (std::size_t i = 0; i < 3 - padding; ++i)
            bytes.push_back(static_cast<char>(group >> (16 - 8 * i) & 0xff));
    }
    return bytes;
}

// A body's (or a character's) part of Jolt's state at the last step as a physics state field: its ID and, unless it is
// static, its motion and sleep and the contacts it owns, which Jolt carries into the next step (see EntityPart), then
// the character's own state. 'statics' are the IDs of the world's static bodies, sorted (see EntityPart).
auto savePhysicsState(const JPH::PhysicsSystem& physics, JPH::BodyID body, std::span<const std::uint32_t> statics, const JPH::CharacterVirtual* character)
    -> std::string
{
    ByteRecorder recorder;
    if (!std::ranges::binary_search(statics, body.GetIndexAndSequenceNumber()))
    {
        const EntityPart part{ body, statics };
        physics.SaveState(recorder, JPH::EStateRecorderState::Global | JPH::EStateRecorderState::Bodies | JPH::EStateRecorderState::Contacts, &part);
    }
    if (character)
        character->SaveState(recorder);
    const auto state = std::move(recorder).bytes();
    const PhysicsStateHeader header{
        .magic = PHYSICS_STATE_MAGIC,
        .jolt = JOLT_VERSION,
        .real = sizeof(JPH::Real),
        .body = body.GetIndexAndSequenceNumber(),
        .checksum = fnv1a(state),
    };
    std::string bytes(sizeof(header), '\0');
    std::memcpy(bytes.data(), &header, sizeof(header));
    bytes += state;
    return encodeBase64(bytes);
}

// A physics state field read back: the body's ID, and the state savePhysicsState wrote after it.
struct SavedPhysics
{
    JPH::BodyID body;
    std::string state;
};

auto readPhysicsState(std::string_view field) -> std::expected<SavedPhysics, std::string>
{
    const auto bytes = decodeBase64(field);
    if (!bytes)
        return std::unexpected{ std::string{ "it is not base64" } };
    PhysicsStateHeader header{};
    if (bytes->size() < sizeof(header))
        return std::unexpected{ std::string{ "it is too short" } };
    std::memcpy(&header, bytes->data(), sizeof(header));
    auto state = bytes->substr(sizeof(header));
    if (header.magic != PHYSICS_STATE_MAGIC || fnv1a(state) != header.checksum)
        return std::unexpected{ std::string{ "it is damaged" } };
    if (header.jolt != JOLT_VERSION || header.real != sizeof(JPH::Real))
        return std::unexpected{ std::string{ "another version of the physics wrote it" } };
    return SavedPhysics{ .body = JPH::BodyID{ header.body }, .state = std::move(state) };
}

// The header of an askedMotion field (RigidBody::askedMotion, CharacterController::askedMotion). The calls follow it,
// each its kind, its value and its point.
struct RequestsHeader
{
    std::uint32_t magic;
    std::uint32_t version;
    std::uint64_t checksum; // FNV-1a of the calls after the header
};

constexpr std::uint32_t REQUESTS_MAGIC{ 0x4d414541 }; // "AEAM"
constexpr std::uint32_t REQUESTS_VERSION{ 1 };

// What scripts asked of a body or character that isn't made yet as an askedMotion field.
auto encodeRequests(std::span<const MotionRequest> requests) -> std::string
{
    ByteRecorder recorder;
    for (const auto& request : requests)
    {
        recorder.Write(std::to_underlying(request.kind));
        for (const auto& vector : { request.value, request.point })
        {
            for (const float component : { vector.x, vector.y, vector.z })
                recorder.Write(component);
        }
    }
    const auto calls = std::move(recorder).bytes();
    const RequestsHeader header{ .magic = REQUESTS_MAGIC, .version = REQUESTS_VERSION, .checksum = fnv1a(calls) };
    std::string bytes(sizeof(header), '\0');
    std::memcpy(bytes.data(), &header, sizeof(header));
    bytes += calls;
    return encodeBase64(bytes);
}

// An askedMotion field read back: what encodeRequests wrote.
auto decodeRequests(std::string_view field) -> std::expected<std::vector<MotionRequest>, std::string>
{
    const auto bytes = decodeBase64(field);
    if (!bytes)
        return std::unexpected{ std::string{ "it is not base64" } };
    RequestsHeader header{};
    if (bytes->size() < sizeof(header))
        return std::unexpected{ std::string{ "it is too short" } };
    std::memcpy(&header, bytes->data(), sizeof(header));
    auto calls = bytes->substr(sizeof(header));
    if (header.magic != REQUESTS_MAGIC || fnv1a(calls) != header.checksum)
        return std::unexpected{ std::string{ "it is damaged" } };
    if (header.version != REQUESTS_VERSION)
        return std::unexpected{ std::string{ "another version of the engine wrote it" } };

    std::vector<MotionRequest> requests;
    ByteRecorder recorder{ std::move(calls) };
    while (!recorder.readAll())
    {
        std::uint32_t kind{ 0 };
        recorder.Read(kind);
        MotionRequest request{};
        for (auto* vector : { &request.value, &request.point })
        {
            for (float* component : { &vector->x, &vector->y, &vector->z })
                recorder.Read(*component);
        }
        if (recorder.IsFailed() || kind > std::to_underlying(MotionRequest::Kind::ImpulseAt))
            return std::unexpected{ std::string{ "it holds no calls the physics knows" } };
        request.kind = static_cast<MotionRequest::Kind>(kind);
        requests.push_back(request);
    }
    return requests;
}

// The state field for what was asked of the entity's next body or character, or null without a component that has one: then
// it gets no body that takes a call.
auto askedMotionField(world::Registry& registry, world::Entity entity) -> std::string*
{
    if (registry.has<CharacterController>(entity))
        return &registry.get<CharacterController>(entity).askedMotion;
    if (registry.has<RigidBody>(entity))
        return &registry.get<RigidBody>(entity).askedMotion;
    return nullptr;
}

// The saved physics state a body or character is made from, taken out of its field; none for an empty field or, with a
// warning, one that can't be read.
auto takePhysicsState(world::Registry& registry, world::Entity entity, std::string& field) -> std::optional<SavedPhysics>
{
    if (field.empty())
        return std::nullopt;
    auto saved = readPhysicsState(std::exchange(field, {}));
    if (!saved)
    {
        log::warn("The entity '{}' ignores its saved physics state ({}): it plays on from its saved motion", nameOf(registry, entity), saved.error());
        return std::nullopt;
    }
    return std::move(*saved);
}
}

struct PhysicsSystem::Impl
{
    struct Body
    {
        JPH::BodyID id;
        MotionType motionType;
        // A dynamic body's pose before and after the last step, for the frame's blend
        math::Float3 previousLocation;
        math::Quat previousRotation;
        math::Float3 location;
        math::Quat rotation;
        LiveFields given; // What its RigidBody held when the body last took it
    };

    struct Character
    {
        JPH::Ref<JPH::CharacterVirtual> character;
        JPH::ObjectLayer layer; // Its inner body's, which its movement collides by
        // Its capsule's size, whatever a script wrote into its controller
        float radius;
        float height;
        // Its feet before and after the last step, for the frame's blend
        math::Float3 previousLocation;
        math::Float3 location;
        // What linearVelocity reports: slidVelocity after the last step, or the velocity set since
        math::Float3 velocity{ 0.0f };
        CharacterGround ground;                 // After the last step (or a restore, teleport or resize)
        std::vector<CharacterContact> contacts; // In the last step
    };

    // What the next step makes of an entity that waits for it
    enum class Awaited
    {
        Nothing, // It has no Collider, or one whose collision mesh is still loading
        StaticBody,
        KinematicBody,
        DynamicBody,
        Character,
    };

    static constexpr JPH::uint MAX_BODIES{ 65536 };
    static constexpr JPH::uint MAX_BODY_PAIRS{ 65536 };
    static constexpr JPH::uint MAX_CONTACT_CONSTRAINTS{ 10240 };
    static constexpr std::size_t TEMP_ALLOCATOR_BYTES{ 10 * 1024 * 1024 };
    static constexpr float PENETRATION_SLOP{ 0.002f };
    static constexpr float MAX_RESIZE_PENETRATION{ 1.5f * PENETRATION_SLOP }; // Into the capsule with its padding, as in Jolt's own character sample

    JoltUser jolt; // First, so Jolt's process-wide state outlives the rest
    CollisionLayers collisionLayers;
    BroadPhaseLayers broadPhase;
    ObjectVsBroadPhase objectVsBroadPhase;
    ObjectPairs objectPairs{ collisionLayers };
    JPH::TempAllocatorImpl temp{ TEMP_ALLOCATOR_BYTES };
    JPH::JobSystemSingleThreaded jobs{ JPH::cMaxPhysicsJobs };
    ContactCollector contacts; // Before the physics, which calls it
    JPH::PhysicsSystem physics;

    std::unordered_map<entt::entity, Body> bodies;
    std::unordered_map<entt::entity, Character> characters;
    std::unordered_set<entt::entity> pending; // Entities whose Collider, RigidBody or CharacterController came or went since the last step
    std::unordered_set<entt::entity> waiting; // Entities whose collider's collision mesh is pending: each step tries again
    std::unordered_set<entt::entity> lost;    // Entities whose body went with their Collider since the last step: one the next step makes replaces it
    // What scripts asked of the entities in pending and waiting, in call order, for the body or character a later step makes
    std::unordered_map<entt::entity, std::vector<MotionRequest>> requests;
    std::vector<entt::entity> saved;      // Entities whose state fields onSnapshot set: the next step clears them again
    std::vector<entt::entity> savedAsked; // Entities whose askedMotion onSnapshot set, cleared likewise: what else one that waits for its mesh was restored with stays
    std::vector<entt::entity> restored;   // Made from a saved motion: they look for their ground once the rest is made
    // Made from a saved physics state with their body's saved ID: Jolt gets their states back once the rest is made
    std::vector<std::pair<entt::entity, std::string>> restoring;
    std::vector<ContactPair> touching;    // Sorted: the pairs that sent a ContactBegin and no ContactEnd yet
    MeshShapes meshShapes;                // Kept until the bodies go (removeAll), so a reloaded mesh changes them at begin
    world::Registry* registry{ nullptr }; // The registry of the world it is attached to: where the contact events go

    explicit Impl(CollisionLayers layers) :
        collisionLayers{ std::move(layers) }
    {
        physics.Init(MAX_BODIES, 0, MAX_BODY_PAIRS, MAX_CONTACT_CONSTRAINTS, broadPhase, objectVsBroadPhase, objectPairs);
        physics.SetGravity(toJolt(DEFAULT_GRAVITY));
        physics.SetContactListener(&contacts);
        // Resting bodies sink into each other by up to the penetration slop (Jolt: 2 cm), which shows; 2 mm still rests
        // without jitter.
        auto settings = physics.GetPhysicsSettings();
        settings.mPenetrationSlop = PENETRATION_SLOP;
        physics.SetPhysicsSettings(settings);
    }

    Impl(const Impl&) = delete;
    auto operator=(const Impl&) -> Impl& = delete;

    ~Impl() { removeAll(); }

    // Wakes the sleeping bodies in 'bounds': Jolt leaves a body asleep when what it rests on goes, or is suddenly elsewhere
    // or smaller.
    void wakeBodiesIn(const JPH::AABox& bounds)
    {
        JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> found;
        physics.GetBroadPhaseQuery().CollideAABox(bounds, found);
        // A restored world must step like the saved one, whose broad phase holds other (wider) bounds in another order:
        // take the bodies by their own bounds, sorted.
        std::vector<JPH::BodyID> inBounds;
        for (const auto id : found.mHits)
        {
            const JPH::BodyLockRead lock{ physics.GetBodyLockInterface(), id };
            if (lock.Succeeded() && lock.GetBody().GetWorldSpaceBounds().Overlaps(bounds))
                inBounds.push_back(id);
        }
        std::sort(inBounds.begin(), inBounds.end()); // Jolt's BodyID has no operator>, which std::ranges::sort asks for
        physics.GetBodyInterface().ActivateBodies(inBounds.data(), static_cast<int>(inBounds.size()));
    }

    // Where bodies may rest on the body, nothing for a sensor.
    [[nodiscard]] auto restingBounds(JPH::BodyID id) const -> std::optional<JPH::AABox>
    {
        const JPH::BodyLockRead lock{ physics.GetBodyLockInterface(), id };
        if (!lock.Succeeded() || lock.GetBody().IsSensor())
            return std::nullopt;
        auto bounds = lock.GetBody().GetWorldSpaceBounds();
        bounds.ExpandBy(JPH::Vec3::sReplicate(physics.GetPhysicsSettings().mSpeculativeContactDistance)); // Contacts reach this far
        return bounds;
    }

    // Removes the entity's body (not its character) and wakes the bodies around it; false when it has none.
    auto removeBody(entt::entity entity) -> bool
    {
        const auto found = bodies.find(entity);
        if (found == bodies.end())
            return false;
        const auto bounds = restingBounds(found->second.id);
        auto& bodyInterface = physics.GetBodyInterface();
        bodyInterface.RemoveBody(found->second.id);
        bodyInterface.DestroyBody(found->second.id);
        bodies.erase(found);
        if (bounds)
            wakeBodiesIn(*bounds);
        endContacts(keyOf(entity));
        return true;
    }

    // Removes the entity's character, and with it its inner body.
    void removeCharacter(entt::entity entity)
    {
        if (characters.erase(entity) != 0)
            endContacts(keyOf(entity));
    }

    // Ends the contacts of an entity that lost its body.
    void endContacts(EntityKey entity)
    {
        const auto [first, last] = std::ranges::stable_partition(touching, [entity](const ContactPair& pair) { return !pair.contains(entity); });
        if (registry)
        {
            for (auto pair = first; pair != last; ++pair)
                registry->events().emit(ContactEnd{ .a = entityOf(pair->a), .b = entityOf(pair->b) });
        }
        touching.erase(first, last);
    }

    // The entity's body, if it is dynamic: the only kind velocities, forces and impulses move. Bodies exist only once
    // the system has begun.
    [[nodiscard]] auto dynamicBody(world::Entity entity) const -> std::optional<JPH::BodyID>
    {
        const auto found = bodies.find(entity.id());
        if (found == bodies.end() || found->second.motionType != MotionType::Dynamic)
            return std::nullopt;
        return found->second.id;
    }

    // What the next step makes of the entity, by its components as they are now; none when it isn't waiting for that step
    // and keeps what it has.
    [[nodiscard]] auto awaited(const world::Registry& registry, world::Entity entity) const -> std::optional<Awaited>
    {
        if ((!pending.contains(entity.id()) && !waiting.contains(entity.id())) || !registry.valid(entity))
            return std::nullopt;
        if (characters.contains(entity.id())) // createBody leaves it as it moves
            return std::nullopt;
        if (registry.has<CharacterController>(entity))
            return Awaited::Character;
        if (!registry.has<Collider>(entity) || waitsForMesh(registry.get<Collider>(entity)))
            return Awaited::Nothing;
        if (!registry.has<RigidBody>(entity))
            return Awaited::StaticBody;
        switch (registry.get<RigidBody>(entity).motionType)
        {
        case MotionType::Static: return Awaited::StaticBody;
        case MotionType::Kinematic: return Awaited::KinematicBody;
        case MotionType::Dynamic: return Awaited::DynamicBody;
        }
        return Awaited::Nothing;
    }

    // Why the next step makes no body or character of an entity that is alive and has none
    [[nodiscard]] auto whyNoBody(const world::Registry& registry, world::Entity entity) const -> std::string_view
    {
        if (registry.has<CharacterController>(entity))
            return "its character could not be made, as an earlier warning says";
        if (!registry.has<Collider>(entity))
            return "it has neither a Collider nor a CharacterController";
        if (waitsForMesh(registry.get<Collider>(entity)))
            return "its collision mesh is still loading";
        return "its body could not be made, as an earlier warning says";
    }

    // Why ask or teleport refused an entity that is alive, now that the system has begun
    [[nodiscard]] auto whyRefused(const world::Registry& registry, world::Entity entity) const -> std::string_view
    {
        constexpr std::string_view character{ "it is a character, which takes only a linear velocity" };
        constexpr std::string_view kinematic{ "its body is kinematic, and only a dynamic one takes forces and velocities" };
        const std::string_view stationary = registry.has<RigidBody>(entity) ? "its body is static" : "its body is static, as it has no RigidBody";
        if (const auto next = awaited(registry, entity))
        {
            switch (*next)
            {
            case Awaited::Character: return character;
            case Awaited::KinematicBody: return kinematic;
            case Awaited::StaticBody: return stationary;
            case Awaited::DynamicBody: // Never refused
            case Awaited::Nothing: return whyNoBody(registry, entity);
            }
        }
        if (characters.contains(entity.id()))
            return character;
        if (const auto found = bodies.find(entity.id()); found != bodies.end())
            return found->second.motionType == MotionType::Kinematic ? kinematic : stationary;
        return whyNoBody(registry, entity);
    }

    // Does what a script asked with the entity's dynamic body or character, waking the body; false when it has neither, or
    // a character, which takes only a linear velocity.
    auto apply(world::Entity entity, const MotionRequest& request) -> bool
    {
        using Kind = MotionRequest::Kind;
        const auto value = toJolt(request.value);
        if (const auto found = characters.find(entity.id()); found != characters.end())
        {
            if (request.kind != Kind::LinearVelocity)
                return false;
            found->second.character->SetLinearVelocity(value);
            found->second.velocity = request.value;
            return true;
        }
        const auto id = dynamicBody(entity);
        if (!id)
            return false;
        auto& bodyInterface = physics.GetBodyInterface();
        switch (request.kind)
        {
        case Kind::LinearVelocity: bodyInterface.SetLinearVelocity(*id, value); break;
        case Kind::AngularVelocity: bodyInterface.SetAngularVelocity(*id, value); break;
        case Kind::Force: bodyInterface.AddForce(*id, value, JPH::EActivation::Activate); break;
        case Kind::Torque: bodyInterface.AddTorque(*id, value, JPH::EActivation::Activate); break;
        case Kind::Impulse: bodyInterface.AddImpulse(*id, value); break;
        case Kind::ImpulseAt: bodyInterface.AddImpulse(*id, value, toJoltPosition(request.point)); break;
        }
        return true;
    }

    // Does what a script asks at once, or keeps it for the body or character the next step makes.
    auto ask(const world::Registry& registry, world::Entity entity, const MotionRequest& request) -> bool
    {
        const auto next = awaited(registry, entity);
        if (!next)
            return apply(entity, request);
        const bool takes = next == Awaited::DynamicBody || (next == Awaited::Character && request.kind == MotionRequest::Kind::LinearVelocity);
        if (!takes)
            return false;
        requests[entity.id()].push_back(request);
        apply(entity, request); // The body it replaces, if any, which the getters read until then
        return true;
    }

    // Whether the entity's body is awake: an awake body reports its contacts every step, a sleeping one keeps them. A
    // character reports its contacts every step.
    [[nodiscard]] auto isActive(EntityKey entity) const -> bool
    {
        if (characters.contains(static_cast<entt::entity>(entity)))
            return true;
        const auto found = bodies.find(static_cast<entt::entity>(entity));
        return found != bodies.end() && physics.GetBodyInterface().IsActive(found->second.id);
    }

    // Emits the contact events of the step that just ran: a ContactEnd for each pair that stopped touching, then a
    // ContactBegin for each that started, both in pair order.
    void emitContacts(world::Registry& registry)
    {
        auto reports = contacts.take();
        std::ranges::stable_sort(reports, {}, &ContactReport::pair);
        const auto [first, last] = std::ranges::unique(reports, {}, &ContactReport::pair);
        reports.erase(first, last);
        const auto reported = [&reports](const ContactPair& pair) { return std::ranges::binary_search(reports, pair, {}, &ContactReport::pair); };

        // Touching now: the pairs reported in this step, and the earlier ones whose bodies all sleep (Jolt reports
        // nothing for them, but they still touch).
        std::vector<ContactPair> now;
        now.reserve(reports.size() + touching.size());
        for (const auto& report : reports)
            now.push_back(report.pair);
        for (const auto& pair : touching)
        {
            if (!reported(pair) && !isActive(pair.a) && !isActive(pair.b))
                now.push_back(pair);
        }
        std::ranges::sort(now);

        auto& events = registry.events();
        std::vector<ContactPair> ended;
        std::ranges::set_difference(touching, now, std::back_inserter(ended));
        for (const auto& pair : ended)
            events.emit(ContactEnd{ .a = entityOf(pair.a), .b = entityOf(pair.b) });
        for (const auto& report : reports)
        {
            if (!std::ranges::binary_search(touching, report.pair))
                events.emit(ContactBegin{ .a = entityOf(report.pair.a), .b = entityOf(report.pair.b), .point = report.point, .normal = report.normal });
        }
        touching = std::move(now);
    }

    void removeAll()
    {
        auto& bodyInterface = physics.GetBodyInterface();
        for (const auto& [entity, body] : bodies)
        {
            bodyInterface.RemoveBody(body.id);
            bodyInterface.DestroyBody(body.id);
        }
        bodies.clear();
        characters.clear();
        pending.clear();
        waiting.clear();
        lost.clear();
        requests.clear();
        saved.clear();
        savedAsked.clear();
        restored.clear();
        restoring.clear();
        touching.clear();
        contacts.take();
        meshShapes.clear();
    }

    // Gives the entity a character for its CharacterController, or else a body for its Collider, replacing the one it
    // had; none without either.
    void createBody(world::Registry& registry, world::Entity entity)
    {
        // A Collider or RigidBody that came or went on a character changes nothing: it stays as it moves.
        if (characters.contains(entity.id()) && registry.has<CharacterController>(entity))
        {
            if (registry.has<Collider>(entity) || registry.has<RigidBody>(entity))
                log::warn("The entity '{}' has a CharacterController and a Collider or RigidBody: it is a character, they do nothing", nameOf(registry, entity));
            return;
        }
        const bool replaces = removeBody(entity.id()) || lost.contains(entity.id());
        removeCharacter(entity.id());
        if (registry.has<CharacterController>(entity))
        {
            createCharacter(registry, entity);
            return;
        }
        if (!registry.has<Collider>(entity))
            return;

        auto* rigidBody = registry.has<RigidBody>(entity) ? &registry.get<RigidBody>(entity) : nullptr;
        const auto motionType = rigidBody ? rigidBody->motionType : MotionType::Static;
        auto pose = math::decomposeTRS(world::globalFromTransforms(registry, entity).matrix);
        // A restored dynamic body starts from its pose at the last step, not the Transform's blended one
        const bool fromSave = rigidBody && rigidBody->saved.set && motionType == MotionType::Dynamic;
        if (fromSave)
        {
            pose.location = rigidBody->saved.location;
            pose.rotation = rigidBody->saved.rotation;
        }

        auto& collider = registry.get<Collider>(entity);
        if (waitsForMesh(collider))
        {
            waiting.insert(entity.id());
            return;
        }
        auto saved = takePhysicsState(registry, entity, collider.physicsState);
        if (motionType != MotionType::Static && std::holds_alternative<MeshShape>(collider.shape))
        {
            log::warn("The entity '{}' has no body: a triangle mesh can only be static (give a moving body a convex hull)", nameOf(registry, entity));
            return;
        }
        auto shape = makeShape(collider, pose.scale, meshShapes);
        if (!shape)
        {
            log::warn("The entity '{}' has no body: {}", nameOf(registry, entity), shape.error());
            return;
        }

        const bool moving = motionType != MotionType::Static;
        const auto layer = objectLayer(layerIndex(collisionLayers, registry, entity, collider.layer), moving);
        JPH::BodyCreationSettings settings{ *shape, toJoltPosition(pose.location), toJolt(pose.rotation), toJolt(motionType), layer };
        settings.mUserData = toUserData(entity.id());
        // Jolt pairs a sensor with every kinematic body (a character's inner body too), so a static sensor needs no
        // mCollideKinematicVsNonDynamic; a character's CharacterVirtual walks through it.
        settings.mIsSensor = collider.sensor;
        const auto live = rigidBody ? liveFields(*rigidBody) : LiveFields{};
        if (rigidBody)
        {
            settings.mFriction = live.friction;
            settings.mRestitution = live.restitution;
            settings.mLinearDamping = live.linearDamping;
            settings.mAngularDamping = live.angularDamping;
            settings.mGravityFactor = live.gravityFactor;
            if (motionType == MotionType::Dynamic)
            {
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                settings.mMassPropertiesOverride.mMass = std::max(rigidBody->mass, 1.0e-3f);
            }
            if (fromSave)
            {
                settings.mLinearVelocity = toJolt(rigidBody->saved.velocity);
                settings.mAngularVelocity = toJolt(rigidBody->saved.angularVelocity);
            }
        }

        auto& bodyInterface = physics.GetBodyInterface();
        // A restored body takes its saved ID: Jolt orders the contacts it solves by their bodies' IDs
        JPH::Body* created = saved ? bodyInterface.CreateBodyWithID(saved->body, settings) : nullptr;
        if (saved && !created)
        {
            log::warn("The entity '{}' ignores its saved physics state: another body has its ID", nameOf(registry, entity));
            saved.reset();
        }
        if (!created)
            created = bodyInterface.CreateBody(settings);
        if (!created)
        {
            log::warn("The physics world is full: an entity has no body ({} bodies)", MAX_BODIES);
            return;
        }
        const auto id = created->GetID();
        bodyInterface.AddBody(id, moving ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
        // Not in the settings: Jolt asserts there on one above its maximum, and limits it here
        if (motionType == MotionType::Dynamic && !fromSave && !replaces)
            bodyInterface.SetLinearVelocity(id, toJolt(rigidBody->initialVelocity));
        if (saved && !saved->state.empty())
            restoring.emplace_back(entity.id(), std::move(saved->state));
        if (rigidBody)
            rigidBody->saved.set = false;
        bodies.emplace(entity.id(), Body{
                                        .id = id,
                                        .motionType = motionType,
                                        .previousLocation = pose.location,
                                        .previousRotation = pose.rotation,
                                        .location = pose.location,
                                        .rotation = pose.rotation,
                                        .given = live,
                                    });
        if (moving && !registry.has<DynamicTag>(entity))
            registry.add<DynamicTag>(entity);
    }

    void createCharacter(world::Registry& registry, world::Entity entity)
    {
        if (registry.has<Collider>(entity) || registry.has<RigidBody>(entity))
            log::warn("The entity '{}' has a CharacterController and a Collider or RigidBody: it is a character, they do nothing", nameOf(registry, entity));

        auto& controller = registry.get<CharacterController>(entity);
        auto shape = characterShape(controller.radius, controller.height);
        if (!shape)
        {
            log::warn("The entity '{}' is no character: {}", nameOf(registry, entity), shape.error());
            return;
        }

        const JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings{};
        settings->mShape = *shape;
        settings->mUp = toJolt(math::worldUp);
        settings->mSupportingVolume = supportingVolume(controller.radius);
        settings->mMaxSlopeAngle = controller.maxSlope;
        settings->mMaxStrength = controller.pushStrength;
        settings->mInnerBodyShape = *shape;
        settings->mInnerBodyLayer = objectLayer(layerIndex(collisionLayers, registry, entity, controller.layer), true);

        // A restored character starts from its feet at the last step, not the Transform's blended ones, and its inner
        // body takes its saved ID
        const bool fromSave = controller.saved.set;
        const auto feet = fromSave ? controller.saved.location : math::decomposeTRS(world::globalFromTransforms(registry, entity).matrix).location;
        auto saved = takePhysicsState(registry, entity, controller.physicsState);
        if (saved)
            settings->mInnerBodyIDOverride = saved->body;
        const auto make = [&] {
            return JPH::Ref<JPH::CharacterVirtual>{ new JPH::CharacterVirtual{ settings, toJoltPosition(feet), JPH::Quat::sIdentity(), toUserData(entity.id()), &physics } };
        };
        auto made = make();
        if (saved && made->GetInnerBodyID() != saved->body)
        {
            log::warn("The entity '{}' ignores its saved physics state: another body has its ID", nameOf(registry, entity));
            saved.reset();
            settings->mInnerBodyIDOverride = JPH::BodyID{};
            made = make();
        }
        Character character{
            .character = std::move(made),
            .layer = settings->mInnerBodyLayer,
            .radius = controller.radius,
            .height = controller.height,
            .previousLocation = feet,
            .location = feet,
        };
        if (fromSave)
        {
            character.character->SetLinearVelocity(toJolt(controller.saved.velocity));
            character.velocity = controller.saved.velocity;
            controller.saved.set = false;
        }
        // Jolt's restored state holds the ground it stood on; without one it looks for it once the rest is made
        if (saved && !saved->state.empty())
            restoring.emplace_back(entity.id(), std::move(saved->state));
        else if (fromSave)
            restored.push_back(entity.id());
        characters.emplace(entity.id(), std::move(character));
        if (!registry.has<DynamicTag>(entity))
            registry.add<DynamicTag>(entity);
    }

    // Keeps what Jolt found the character standing on, for characterGround and its controller.
    void recordGround(Character& character, CharacterController& controller) const
    {
        const auto& virtualCharacter = *character.character;
        character.ground = {
            .state = fromJolt(virtualCharacter.GetGroundState()),
            .normal = fromJolt(JPH::RVec3{ virtualCharacter.GetGroundNormal() }),
            .velocity = fromJolt(JPH::RVec3{ virtualCharacter.GetGroundVelocity() }),
            .entity = Entity{ *registry, {} },
        };
        // From the body: Jolt restores the ground without its user data
        const JPH::BodyLockRead lock{ physics.GetBodyLockInterface(), virtualCharacter.GetGroundBodyID() };
        if (lock.Succeeded())
            character.ground.entity = Entity{ *registry, entityOf(lock.GetBody().GetUserData()) };
        controller.grounded = character.ground.state == GroundState::OnGround;
    }

    // Moves each character by its desired velocity and gravity for a step, and keeps and reports what it touches.
    void moveCharacters(world::Registry& registry, float stepSeconds)
    {
        const auto up = toJolt(math::worldUp);
        const auto worldGravity = physics.GetGravity();
        const SolidBodyFilter bodyFilter;
        const JPH::ShapeFilter shapeFilter;
        auto& bodyInterface = physics.GetBodyInterface();

        for (auto& [entity, character] : characters)
        {
            auto& controller = registry.get<CharacterController>(world::Entity{ entity });
            auto& virtualCharacter = *character.character;
            const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter{ objectVsBroadPhase, character.layer };
            const JPH::DefaultObjectLayerFilter layerFilter{ objectPairs, character.layer };
            virtualCharacter.SetMaxSlopeAngle(controller.maxSlope);
            virtualCharacter.SetMaxStrength(controller.pushStrength);
            const auto gravity = worldGravity * controller.gravityFactor;

            // Jolt's recipe: on the ground it moves with the ground, plus a jump; in the air it keeps its vertical
            // speed. Gravity and the walk come on top.
            const auto desired = toJolt(controller.desiredVelocity);
            const float jump = desired.Dot(up);
            const auto walk = desired - jump * up;
            virtualCharacter.UpdateGroundVelocity();
            const auto groundVelocity = virtualCharacter.GetGroundVelocity();
            const auto verticalVelocity = virtualCharacter.GetLinearVelocity().Dot(up) * up;
            const bool towardGround = (verticalVelocity - groundVelocity).Dot(up) < 0.1f;
            auto velocity = virtualCharacter.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround && towardGround
                                ? groundVelocity + jump * up
                                : verticalVelocity;
            velocity += walk + gravity * stepSeconds;
            virtualCharacter.SetLinearVelocity(velocity);

            JPH::CharacterVirtual::ExtendedUpdateSettings update;
            update.mStickToFloorStepDown = -controller.stepHeight * up;
            update.mWalkStairsStepUp = controller.stepHeight * up;
            const auto start = virtualCharacter.GetPosition();
            virtualCharacter.ExtendedUpdate(stepSeconds, gravity, update, broadPhaseFilter, layerFilter, bodyFilter, shapeFilter, temp);

            recordGround(character, controller);
            character.previousLocation = character.location;
            character.location = fromJolt(virtualCharacter.GetPosition());
            const auto moved = JPH::Vec3{ virtualCharacter.GetPosition() - start } - groundVelocity * stepSeconds;
            character.velocity = fromJolt(JPH::RVec3{ slidVelocity(virtualCharacter, moved) });

            character.contacts.clear();
            for (const auto& contact : virtualCharacter.GetActiveContacts())
            {
                if (!contact.mHadCollision || contact.mWasDiscarded || contact.mCharacterB != nullptr)
                    continue;
                // The contact's normal points toward the character
                const auto other = static_cast<EntityKey>(bodyInterface.GetUserData(contact.mBodyB));
                const auto point = fromJolt(contact.mPosition);
                const auto normal = fromJolt(JPH::RVec3{ contact.mContactNormal });
                // Another character is met as its inner body: an event, but none of the bodies characterContacts lists
                if (!characters.contains(static_cast<entt::entity>(other)))
                    character.contacts.push_back({ .entity = Entity{ registry, entityOf(other) }, .point = point, .normal = normal });
                if (auto report = makeReport(keyOf(entity), other, point, -normal))
                    contacts.add(*report);
            }
        }
    }

    // Has the character find the ground where it is, without a step.
    void refreshGround(Character& character, CharacterController& controller)
    {
        const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter{ objectVsBroadPhase, character.layer };
        const JPH::DefaultObjectLayerFilter layerFilter{ objectPairs, character.layer };
        character.character->RefreshContacts(broadPhaseFilter, layerFilter, SolidBodyFilter{}, JPH::ShapeFilter{}, temp);
        recordGround(character, controller);
    }

    // Has each restored character find the ground it stood on, which its first step reads to choose between walking and
    // falling, once the bodies made with it exist.
    void findGround(world::Registry& registry)
    {
        for (const auto entity : std::exchange(restored, {}))
        {
            const auto found = characters.find(entity);
            if (found == characters.end())
                continue;
            auto& character = found->second;
            refreshGround(character, registry.get<CharacterController>(world::Entity{ entity }));
            character.velocity = fromJolt(JPH::RVec3{ slidVelocity(*character.character) });
        }
    }

    // Moves the saved pose of an entity that waits for its body or character, which a restored one (its collision mesh
    // loaded late) is made from instead of its Transform. It keeps its saved velocity; Jolt's saved state, which holds the
    // old pose, goes.
    void moveSavedPose(world::Registry& registry, world::Entity entity, const math::Float3& location, std::optional<math::Quat> rotation)
    {
        if (registry.has<CharacterController>(entity))
        {
            auto& controller = registry.get<CharacterController>(entity);
            controller.saved.location = location;
            controller.physicsState.clear();
            return;
        }
        registry.get<Collider>(entity).physicsState.clear();
        auto& rigidBody = registry.get<RigidBody>(entity);
        rigidBody.saved.location = location;
        if (rotation)
            rigidBody.saved.rotation = *rotation;
    }

    auto teleport(world::Registry& registry, world::Entity entity, const math::Float3& location, std::optional<math::Quat> rotation) -> bool
    {
        if (const auto found = characters.find(entity.id()); found != characters.end())
        {
            auto& character = found->second;
            auto& virtualCharacter = *character.character;
            if (const auto bounds = restingBounds(virtualCharacter.GetInnerBodyID()))
                wakeBodiesIn(*bounds);
            virtualCharacter.SetPosition(toJoltPosition(location));
            // The velocity it reports, but along the up axis no more than Jolt's, which the last step asked for: the
            // slope it climbed lifts it no longer. The other way round, Jolt's still falls after a landing.
            const auto up = toJolt(math::worldUp);
            const auto reported = toJolt(character.velocity);
            const float rise = reported.Dot(up);
            const float asked = virtualCharacter.GetLinearVelocity().Dot(up);
            const auto velocity = std::abs(asked) < std::abs(rise) ? reported + (asked - rise) * up : reported;
            virtualCharacter.SetLinearVelocity(velocity);
            character.velocity = fromJolt(JPH::RVec3{ velocity });
            character.previousLocation = location;
            character.location = location;
            character.contacts.clear();
            // Its next step reads the ground to choose between walking and falling
            refreshGround(character, registry.get<CharacterController>(entity));
            writePose(registry, entity, location, rotation);
            return true;
        }

        const auto found = bodies.find(entity.id());
        if (found == bodies.end() || found->second.motionType == MotionType::Static)
        {
            // The next step makes its body or character where its Transform is
            const auto next = awaited(registry, entity);
            if (next != Awaited::KinematicBody && next != Awaited::DynamicBody && next != Awaited::Character)
                return false;
            writePose(registry, entity, location, rotation);
            moveSavedPose(registry, entity, location, rotation);
            return true;
        }
        auto& body = found->second;
        if (const auto bounds = restingBounds(body.id))
            wakeBodiesIn(*bounds);
        // A kinematic body's rotation is its Transform's, which a script may have turned since the last step
        const auto turned = rotation                                 ? *rotation
                            : body.motionType == MotionType::Dynamic ? body.rotation
                                                                     : math::decomposeTRS(world::globalFromTransforms(registry, entity).matrix).rotation;
        physics.GetBodyInterface().SetPositionAndRotation(body.id, toJoltPosition(location), toJolt(turned), JPH::EActivation::Activate);
        body.previousLocation = location;
        body.previousRotation = turned;
        body.location = location;
        body.rotation = turned;
        writePose(registry, entity, location, turned);
        return true;
    }

    // Whether the capsule fits; the error is why it can't be asked.
    auto resizeCharacter(world::Registry& registry, world::Entity entity, float radius, float height) -> std::expected<bool, std::string_view>
    {
        const auto found = characters.find(entity.id());
        if (found == characters.end())
        {
            if (!registry.has<CharacterController>(entity))
                return std::unexpected{ "it has no CharacterController" };
            if (awaited(registry, entity) == Awaited::Character)
                return std::unexpected{ "the next fixed step makes its character, at the size its CharacterController holds then" };
            return std::unexpected{ whyNoBody(registry, entity) };
        }
        auto& character = found->second;
        auto& controller = registry.get<CharacterController>(entity);
        // A script may ask for its stance's size every step: that wakes nothing
        if (radius == character.radius && height == character.height)
        {
            controller.radius = radius;
            controller.height = height;
            return true;
        }
        const auto shape = characterShape(radius, height);
        if (!shape) // Its own text holds the sizes, which may change from call to call
            return std::unexpected{ "a capsule needs a radius above zero and a height above twice its radius" };

        auto& virtualCharacter = *character.character;
        const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter{ objectVsBroadPhase, character.layer };
        const JPH::DefaultObjectLayerFilter layerFilter{ objectPairs, character.layer };
        // SetShape also finds the ground under the new capsule, by the supporting volume
        const auto oldVolume = virtualCharacter.GetSupportingVolume();
        virtualCharacter.SetSupportingVolume(supportingVolume(radius));
        if (!virtualCharacter.SetShape(*shape, MAX_RESIZE_PENETRATION, broadPhaseFilter, layerFilter, SolidBodyFilter{}, JPH::ShapeFilter{}, temp))
        {
            virtualCharacter.SetSupportingVolume(oldVolume);
            return false;
        }
        // While it has its old shape, which bodies may rest on
        if (const auto bounds = restingBounds(virtualCharacter.GetInnerBodyID()))
            wakeBodiesIn(*bounds);
        virtualCharacter.SetInnerBodyShape(*shape);

        character.radius = radius;
        character.height = height;
        controller.radius = radius;
        controller.height = height;
        recordGround(character, controller);
        return true;
    }

    // Gives Jolt back the saved states of the bodies and characters just made with their saved IDs, one part each, now
    // that every body their contacts name exists. A last part without bodies or contacts ends the restore: Jolt then
    // refreshes the broad phase and takes the restored contacts as the last step's, so the next step warm-starts its
    // solver from them as the saved world's would have.
    void restoreStates(world::Registry& registry)
    {
        if (restoring.empty())
            return;
        for (auto& [handle, state] : std::exchange(restoring, {}))
        {
            const world::Entity entity{ handle };
            ByteRecorder recorder{ std::move(state) };
            recorder.SetIsLastPart(false);
            const bool restoredBodies = physics.RestoreState(recorder);
            if (const auto found = characters.find(handle); found != characters.end())
            {
                auto& character = *found->second.character;
                character.RestoreState(recorder);
                found->second.velocity = fromJolt(JPH::RVec3{ slidVelocity(character) });
                recordGround(found->second, registry.get<CharacterController>(entity));
            }
            if (!restoredBodies || !recorder.readAll())
                log::warn("The entity '{}' did not get all of its saved physics state back: it plays on from its saved motion", nameOf(registry, entity));
        }
        const NoPart nothing;
        ByteRecorder last;
        physics.SaveState(last, JPH::EStateRecorderState::Bodies | JPH::EStateRecorderState::Contacts, &nothing);
        physics.RestoreState(last);
    }

    // Gives each of the entities (valid ones, sorted by StableId) a body or character as createBody does. Those with a
    // saved physics state come first, so no other body takes the ID one of them saved. Then does what scripts asked of them
    // before they were made.
    void createBodies(world::Registry& registry, std::vector<entt::entity>& entities)
    {
        takeAsked(registry, entities);
        std::ranges::stable_partition(entities, [&registry](entt::entity handle) {
            const world::Entity entity{ handle };
            return (registry.has<Collider>(entity) && !registry.get<Collider>(entity).physicsState.empty()) || (registry.has<CharacterController>(entity) && !registry.get<CharacterController>(entity).physicsState.empty());
        });
        for (const auto entity : entities)
            createBody(registry, world::Entity{ entity });
        restoreStates(registry);
        findGround(registry);
        doAsked(entities);
    }

    // Takes what was asked of the entities before the save game they come from out of their state fields, to do it with what
    // was asked since.
    void takeAsked(world::Registry& registry, std::span<const entt::entity> entities)
    {
        for (const auto handle : entities)
        {
            const world::Entity entity{ handle };
            auto* field = askedMotionField(registry, entity);
            if (!field || field->empty())
                continue;
            auto asked = decodeRequests(std::exchange(*field, {}));
            if (!asked)
            {
                log::warn("The entity '{}' ignores what was asked of its body before the save game ({})", nameOf(registry, entity), asked.error());
                continue;
            }
            auto& kept = requests[handle];
            kept.insert_range(kept.begin(), std::move(*asked));
        }
    }

    // Does what was asked of the entities with the bodies and characters just made. It stays kept for one that waits for
    // its collision mesh, and goes for one that got no body, or one that doesn't take it.
    void doAsked(std::span<const entt::entity> entities)
    {
        for (const auto entity : entities)
        {
            if (waiting.contains(entity))
                continue;
            const auto asked = requests.extract(entity);
            if (!asked)
                continue;
            for (const auto& request : asked.mapped())
                apply(world::Entity{ entity }, request);
        }
    }

    // Clears the state fields that onSnapshot set on this world's own bodies and characters, which keep moving: a body
    // made for one of them later (its Collider or RigidBody changed) starts from its Transform, not a stale saved state.
    void clearSnapshotted(world::Registry& registry)
    {
        for (const auto handle : std::exchange(saved, {}))
        {
            const world::Entity entity{ handle };
            if (!registry.valid(entity))
                continue;
            if (registry.has<RigidBody>(entity))
                registry.get<RigidBody>(entity).saved.set = false;
            if (registry.has<Collider>(entity))
                registry.get<Collider>(entity).physicsState.clear();
            if (registry.has<CharacterController>(entity))
            {
                auto& controller = registry.get<CharacterController>(entity);
                controller.saved.set = false;
                controller.physicsState.clear();
            }
        }
        for (const auto handle : std::exchange(savedAsked, {}))
        {
            const world::Entity entity{ handle };
            if (!registry.valid(entity))
                continue;
            // Both: a body may have turned into a character since
            if (registry.has<RigidBody>(entity))
                registry.get<RigidBody>(entity).askedMotion.clear();
            if (registry.has<CharacterController>(entity))
                registry.get<CharacterController>(entity).askedMotion.clear();
        }
    }

    // Gives each dynamic and kinematic body what a script wrote into its RigidBody's live fields since it last took them,
    // and wakes a dynamic one whose gravity factor changed.
    void giveLiveFields(const world::Registry& registry)
    {
        std::vector<JPH::BodyID> woken;
        for (auto& [handle, body] : bodies)
        {
            const world::Entity entity{ handle };
            if (body.motionType == MotionType::Static || !registry.has<RigidBody>(entity))
                continue;
            const auto live = liveFields(registry.get<RigidBody>(entity));
            if (live == body.given)
                continue;
            const JPH::BodyLockWrite lock{ physics.GetBodyLockInterface(), body.id };
            if (!lock.Succeeded())
                continue;
            auto& joltBody = lock.GetBody();
            joltBody.SetFriction(live.friction);
            joltBody.SetRestitution(live.restitution);
            if (body.motionType == MotionType::Dynamic)
            {
                auto& motion = *joltBody.GetMotionProperties();
                motion.SetLinearDamping(live.linearDamping);
                motion.SetAngularDamping(live.angularDamping);
                motion.SetGravityFactor(live.gravityFactor);
                if (live.gravityFactor != body.given.gravityFactor)
                    woken.push_back(body.id);
            }
            body.given = live;
        }
        std::sort(woken.begin(), woken.end()); // As in wakeBodiesIn: a restored world holds its bodies in another order
        physics.GetBodyInterface().ActivateBodies(woken.data(), static_cast<int>(woken.size()));
    }

    // Creates the bodies of the entities whose Collider or RigidBody changed and of those waiting for a collision mesh
    // (which wait again while it is pending), and removes the bodies of destroyed entities.
    void applyPending(world::Registry& registry)
    {
        auto entities = std::exchange(pending, {}) | std::ranges::to<std::vector>();
        entities.append_range(std::exchange(waiting, {}));
        sortByStableId(registry, entities);
        std::vector<entt::entity> valid;
        for (const auto entity : entities)
        {
            if (registry.valid(world::Entity{ entity }))
                valid.push_back(entity);
            else
                removeBody(entity);
        }
        createBodies(registry, valid);
        lost.clear();
    }
};

PhysicsSystem::PhysicsSystem(CollisionLayers layers) :
    m_impl{ std::make_unique<Impl>(std::move(layers)) }
{
}

PhysicsSystem::~PhysicsSystem() = default;

void PhysicsSystem::onAttach(world::Registry& registry)
{
    m_impl->registry = &registry;
    registry.onConstruct<Collider>().connect<&PhysicsSystem::onBodyChanged>(this);
    registry.onConstruct<RigidBody>().connect<&PhysicsSystem::onBodyChanged>(this);
    registry.onDestroy<RigidBody>().connect<&PhysicsSystem::onBodyChanged>(this);
    registry.onDestroy<Collider>().connect<&PhysicsSystem::onColliderDestroyed>(this);
    registry.onConstruct<CharacterController>().connect<&PhysicsSystem::onBodyChanged>(this);
    registry.onDestroy<CharacterController>().connect<&PhysicsSystem::onCharacterDestroyed>(this);
}

void PhysicsSystem::onDetach(world::Registry& registry)
{
    m_impl->removeAll();
    m_impl->registry = nullptr;
    registry.onConstruct<Collider>().disconnect(this);
    registry.onConstruct<RigidBody>().disconnect(this);
    registry.onDestroy<RigidBody>().disconnect(this);
    registry.onDestroy<Collider>().disconnect(this);
    registry.onConstruct<CharacterController>().disconnect(this);
    registry.onDestroy<CharacterController>().disconnect(this);
}

void PhysicsSystem::onBegin(world::Registry& registry)
{
    m_impl->removeAll();

    std::vector<entt::entity> entities;
    for (const auto entity : registry.view<Collider>())
        entities.push_back(entity);
    for (const auto entity : registry.view<CharacterController>())
        entities.push_back(entity);
    sortByStableId(registry, entities);
    m_impl->createBodies(registry, entities);

    std::size_t bodiesWithoutCollider{ 0 };
    for ([[maybe_unused]] const auto entity : registry.view<RigidBody>(entt::exclude<Collider, CharacterController>))
        ++bodiesWithoutCollider;
    if (bodiesWithoutCollider != 0)
        log::warn("{} entities have a RigidBody and no Collider: they have no body until they get one", bodiesWithoutCollider);

    m_impl->physics.OptimizeBroadPhase();
}

void PhysicsSystem::onFixedUpdate(world::Registry& registry, float stepSeconds)
{
    if (!begun())
        return;
    m_impl->clearSnapshotted(registry);
    m_impl->applyPending(registry);
    m_impl->giveLiveFields(registry);

    auto& bodyInterface = m_impl->physics.GetBodyInterface();
    for (const auto& [entity, body] : m_impl->bodies)
    {
        if (body.motionType != MotionType::Kinematic)
            continue;
        const auto pose = math::decomposeTRS(world::globalFromTransforms(registry, world::Entity{ entity }).matrix);
        bodyInterface.MoveKinematic(body.id, toJoltPosition(pose.location), toJolt(pose.rotation), stepSeconds);
    }

    // Before the step, as Jolt advises: the bodies a character pushed move in it.
    m_impl->moveCharacters(registry, stepSeconds);

    constexpr int collisionSteps{ 1 };
    if (const auto error = m_impl->physics.Update(stepSeconds, collisionSteps, &m_impl->temp, &m_impl->jobs); error != JPH::EPhysicsUpdateError::None)
        log::warn("The physics step ran out of room (Jolt error {}): some contacts were dropped", static_cast<std::uint32_t>(error));

    for (auto& [entity, body] : m_impl->bodies)
    {
        if (body.motionType != MotionType::Dynamic)
            continue;
        JPH::RVec3 location;
        JPH::Quat rotation;
        bodyInterface.GetPositionAndRotation(body.id, location, rotation);
        body.previousLocation = body.location;
        body.previousRotation = body.rotation;
        body.location = fromJolt(location);
        body.rotation = fromJolt(rotation);
    }

    m_impl->emitContacts(registry);
}

void PhysicsSystem::onUpdate(world::Registry& registry, float)
{
    if (!begun())
        return;
    const float alpha = registry.time().alpha;
    for (const auto& [id, body] : m_impl->bodies)
    {
        if (body.motionType != MotionType::Dynamic)
            continue;
        writePose(registry, world::Entity{ id }, math::lerp(body.previousLocation, body.location, alpha), math::slerp(body.previousRotation, body.rotation, alpha));
    }
    for (const auto& [id, character] : m_impl->characters)
        writePose(registry, world::Entity{ id }, math::lerp(character.previousLocation, character.location, alpha), std::nullopt);
}

void PhysicsSystem::onSnapshot(world::Registry& registry)
{
    if (!begun())
        return;
    m_impl->clearSnapshotted(registry); // Of a save made since the last step
    // A gravity factor written since the last step wakes its body before its sleep is saved: the body a restored world
    // makes already has the factor, so nothing would wake it there
    m_impl->giveLiveFields(registry);
    const auto& physics = m_impl->physics;
    const auto& bodyInterface = physics.GetBodyInterface();
    std::vector<std::uint32_t> statics;
    for (const auto& [id, body] : m_impl->bodies)
    {
        if (body.motionType == MotionType::Static)
            statics.push_back(body.id.GetIndexAndSequenceNumber());
    }
    std::ranges::sort(statics);
    std::vector<entt::entity> replaced{ std::from_range, m_impl->lost };
    for (const auto& [id, body] : m_impl->bodies)
    {
        const world::Entity entity{ id };
        if (m_impl->awaited(registry, entity)) // The next step replaces it
        {
            replaced.push_back(id);
            continue;
        }
        m_impl->saved.push_back(id);
        if (registry.has<Collider>(entity))
            registry.get<Collider>(entity).physicsState = savePhysicsState(physics, body.id, statics, nullptr);
        if (body.motionType != MotionType::Dynamic || !registry.has<RigidBody>(entity))
            continue;
        auto& rigidBody = registry.get<RigidBody>(entity);
        rigidBody.saved.velocity = fromJolt(JPH::RVec3{ bodyInterface.GetLinearVelocity(body.id) });
        rigidBody.saved.angularVelocity = fromJolt(JPH::RVec3{ bodyInterface.GetAngularVelocity(body.id) });
        rigidBody.saved.location = body.location;
        rigidBody.saved.rotation = body.rotation;
        rigidBody.saved.set = true;
    }
    // A body the next step makes in place of another starts at rest where its Transform is: a restored one does too
    for (const auto id : replaced)
    {
        const world::Entity entity{ id };
        if (m_impl->awaited(registry, entity) != Impl::Awaited::DynamicBody)
            continue;
        const auto pose = math::decomposeTRS(world::globalFromTransforms(registry, entity).matrix);
        registry.get<RigidBody>(entity).saved = { .location = pose.location, .rotation = pose.rotation, .set = true };
        m_impl->saved.push_back(id);
    }
    for (const auto& [id, character] : m_impl->characters)
    {
        auto& controller = registry.get<CharacterController>(world::Entity{ id });
        controller.saved.velocity = fromJolt(JPH::RVec3{ character.character->GetLinearVelocity() });
        controller.saved.location = character.location;
        controller.saved.set = true;
        const auto inner = character.character->GetInnerBodyID();
        controller.physicsState = inner.IsInvalid() ? std::string{} : savePhysicsState(physics, inner, statics, character.character.GetPtr());
        m_impl->saved.push_back(id);
    }
    for (const auto& [id, asked] : m_impl->requests)
    {
        auto* field = askedMotionField(registry, world::Entity{ id });
        if (!field)
            continue;
        *field = encodeRequests(asked);
        m_impl->savedAsked.push_back(id);
    }
}

auto PhysicsSystem::bodyCount() const -> std::size_t
{
    return m_impl->bodies.size();
}

auto PhysicsSystem::hasBody(world::Entity entity) const -> bool
{
    return m_impl->bodies.contains(entity.id());
}

auto PhysicsSystem::hasCharacter(world::Entity entity) const -> bool
{
    return m_impl->characters.contains(entity.id());
}

auto PhysicsSystem::collisionLayers() const -> const CollisionLayers&
{
    return m_impl->collisionLayers;
}

struct SystemAccess
{
    // The simulation of the registry's PhysicsSystem, or null without one
    static auto impl(const world::Registry& registry) -> PhysicsSystem::Impl*
    {
        const auto* system = registry.context<PhysicsSystem>();
        return system ? system->m_impl.get() : nullptr;
    }

    // The simulation of the entity's world, or null for an entity that is null or gone
    static auto impl(Entity entity) -> PhysicsSystem::Impl* { return entity ? impl(entity.registry()) : nullptr; }

    // The simulation for a call that changes it, or null after a warning that the world has none
    static auto implOrWarn(world::Registry& registry) -> PhysicsSystem::Impl*
    {
        auto* found = impl(registry);
        if (!found)
            world::warnOnce(registry, {}, "Nothing moves by physics in this world: it has no PhysicsSystem");
        return found;
    }

    // The same for a call that does something to an entity, which also needs bodies; 'call' is what the warning says can't be
    // done ("add a force")
    static auto implOrWarn(Entity entity, std::string_view call) -> PhysicsSystem::Impl*
    {
        if (!entity)
        {
            refuse(entity, call, "the entity is null or gone");
            return nullptr;
        }
        auto* found = implOrWarn(entity.registry());
        if (found && !entity.registry().context<PhysicsSystem>()->begun())
        {
            refuse(entity, call, "the physics has not begun yet, as in the onCreate of a scene's start");
            return nullptr;
        }
        return found;
    }

    static void refuse(Entity entity, std::string_view call, std::string_view why) { entity.warnOnce(std::format("Cannot {}: {}", call, why)); }

    static auto ask(Entity entity, std::string_view call, const MotionRequest& request) -> bool
    {
        auto* found = implOrWarn(entity, call);
        if (!found)
            return false;
        if (found->ask(entity.registry(), entity, request))
            return true;
        refuse(entity, call, found->whyRefused(entity.registry(), entity));
        return false;
    }
};

auto raycast(world::Registry& registry, const math::Float3& origin, const math::Float3& direction, const CastOptions& options) -> std::optional<RayHit>
{
    const auto* impl = SystemAccess::impl(registry);
    if (!impl)
        return std::nullopt;
    const auto path = castPath(direction, options.maxDistance);
    if (!path)
        return std::nullopt;
    const JPH::RRayCast ray{ toJoltPosition(origin), *path };

    JPH::RayCastResult result;
    const LayerMaskFilter layerFilter{ maskOf(options.layers, registry, impl->collisionLayers) };
    const IgnoreEntityFilter filter{ options.ignore };
    if (!impl->physics.GetNarrowPhaseQuery().CastRay(ray, result, {}, layerFilter, filter))
        return std::nullopt;
    return rayHit(registry, impl->physics, ray, result, options.maxDistance);
}

auto raycastAll(world::Registry& registry, const math::Float3& origin, const math::Float3& direction, const CastOptions& options) -> std::vector<RayHit>
{
    const auto* impl = SystemAccess::impl(registry);
    if (!impl)
        return {};
    const auto path = castPath(direction, options.maxDistance);
    if (!path)
        return {};
    const JPH::RRayCast ray{ toJoltPosition(origin), *path };

    JPH::RayCastSettings settings;
    settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces; // As raycast's CastRay always does
    JPH::ClosestHitPerBodyCollisionCollector<JPH::CastRayCollector> collector;
    const LayerMaskFilter layerFilter{ maskOf(options.layers, registry, impl->collisionLayers) };
    const IgnoreEntityFilter filter{ options.ignore };
    impl->physics.GetNarrowPhaseQuery().CastRay(ray, settings, collector, {}, layerFilter, filter);

    std::vector<RayHit> hits;
    hits.reserve(collector.mHits.size());
    for (const auto& result : collector.mHits)
    {
        if (const auto hit = rayHit(registry, impl->physics, ray, result, options.maxDistance))
            hits.push_back(*hit);
    }
    std::ranges::sort(hits, [](const RayHit& a, const RayHit& b) { return a.distance != b.distance ? a.distance < b.distance : byEntity(a.entity, b.entity); });
    return hits;
}

auto sweepSphere(world::Registry& registry, const math::Float3& origin, float radius, const math::Float3& direction, const CastOptions& options)
    -> std::optional<SweepHit>
{
    const auto* impl = SystemAccess::impl(registry);
    if (!impl || !(radius > 0.0f))
        return std::nullopt;
    JPH::SphereShape sphere{ radius };
    sphere.SetEmbedded(); // On the stack: no reference may delete it
    return sweep(registry, impl->physics, impl->collisionLayers, sphere, JPH::RMat44::sTranslation(toJoltPosition(origin)), direction, options);
}

auto sweepCapsule(world::Registry& registry, const math::Float3& center, const Capsule& capsule, const math::Float3& direction, const CastOptions& options)
    -> std::optional<SweepHit>
{
    const auto* impl = SystemAccess::impl(registry);
    const float halfHeight = cylinderHalfHeight(capsule);
    if (!impl || !(capsule.radius > 0.0f && halfHeight > 0.0f))
        return std::nullopt;
    JPH::CapsuleShape shape{ halfHeight, capsule.radius };
    shape.SetEmbedded();
    return sweep(registry, impl->physics, impl->collisionLayers, shape, JPH::RMat44::sRotationTranslation(uprightCapsule(), toJoltPosition(center)), direction, options);
}

auto overlapSphere(world::Registry& registry, const math::Float3& center, float radius, const OverlapOptions& options) -> std::vector<Entity>
{
    const auto* impl = SystemAccess::impl(registry);
    if (!impl || !(radius > 0.0f))
        return {};
    JPH::SphereShape sphere{ radius };
    sphere.SetEmbedded(); // On the stack: no reference may delete it
    return overlappingEntities(registry, impl->physics, impl->collisionLayers, sphere, JPH::RMat44::sTranslation(toJoltPosition(center)), options);
}

auto overlapBox(world::Registry& registry, const math::Float3& center, const math::Float3& halfExtents, const math::Quat& rotation,
    const OverlapOptions& options) -> std::vector<Entity>
{
    const auto* impl = SystemAccess::impl(registry);
    if (!impl || !(halfExtents.x > 0.0f && halfExtents.y > 0.0f && halfExtents.z > 0.0f))
        return {};
    const float convexRadius = std::min({ JPH::cDefaultConvexRadius, halfExtents.x, halfExtents.y, halfExtents.z });
    JPH::BoxShape box{ toJolt(halfExtents), convexRadius };
    box.SetEmbedded();
    return overlappingEntities(registry, impl->physics, impl->collisionLayers, box, JPH::RMat44::sRotationTranslation(toJolt(rotation), toJoltPosition(center)), options);
}

auto overlapCapsule(world::Registry& registry, const math::Float3& center, const Capsule& capsule, const OverlapOptions& options) -> std::vector<Entity>
{
    const auto* impl = SystemAccess::impl(registry);
    const float halfHeight = cylinderHalfHeight(capsule);
    if (!impl || !(capsule.radius > 0.0f && halfHeight > 0.0f))
        return {};
    JPH::CapsuleShape shape{ halfHeight, capsule.radius };
    shape.SetEmbedded();
    return overlappingEntities(registry, impl->physics, impl->collisionLayers, shape, JPH::RMat44::sRotationTranslation(uprightCapsule(), toJoltPosition(center)), options);
}

auto characterGround(Entity entity) -> std::optional<CharacterGround>
{
    const auto* impl = SystemAccess::impl(entity);
    if (!impl)
        return std::nullopt;
    const auto found = impl->characters.find(entity.id().id());
    if (found == impl->characters.end())
        return std::nullopt;
    return found->second.ground;
}

auto characterContacts(Entity entity) -> std::span<const CharacterContact>
{
    const auto* impl = SystemAccess::impl(entity);
    if (!impl)
        return {};
    const auto found = impl->characters.find(entity.id().id());
    if (found == impl->characters.end())
        return {};
    return found->second.contacts;
}

auto linearVelocity(Entity entity) -> std::optional<math::Float3>
{
    const auto* impl = SystemAccess::impl(entity);
    if (!impl)
        return std::nullopt;
    if (const auto found = impl->characters.find(entity.id().id()); found != impl->characters.end())
        return found->second.velocity;
    const auto id = impl->dynamicBody(entity);
    if (!id)
        return std::nullopt;
    return fromJolt(JPH::RVec3{ impl->physics.GetBodyInterface().GetLinearVelocity(*id) });
}

auto angularVelocity(Entity entity) -> std::optional<math::Float3>
{
    const auto* impl = SystemAccess::impl(entity);
    const auto id = impl ? impl->dynamicBody(entity) : std::nullopt;
    if (!id)
        return std::nullopt;
    return fromJolt(JPH::RVec3{ impl->physics.GetBodyInterface().GetAngularVelocity(*id) });
}

auto setLinearVelocity(Entity entity, const math::Float3& velocity) -> bool
{
    return SystemAccess::ask(entity, "set the linear velocity", { .kind = MotionRequest::Kind::LinearVelocity, .value = velocity });
}

auto setAngularVelocity(Entity entity, const math::Float3& velocity) -> bool
{
    return SystemAccess::ask(entity, "set the angular velocity", { .kind = MotionRequest::Kind::AngularVelocity, .value = velocity });
}

auto addForce(Entity entity, const math::Float3& force) -> bool
{
    return SystemAccess::ask(entity, "add a force", { .kind = MotionRequest::Kind::Force, .value = force });
}

auto addTorque(Entity entity, const math::Float3& torque) -> bool
{
    return SystemAccess::ask(entity, "add a torque", { .kind = MotionRequest::Kind::Torque, .value = torque });
}

auto addImpulse(Entity entity, const math::Float3& impulse) -> bool
{
    return SystemAccess::ask(entity, "add an impulse", { .kind = MotionRequest::Kind::Impulse, .value = impulse });
}

auto addImpulseAt(Entity entity, const math::Float3& impulse, const math::Float3& point) -> bool
{
    return SystemAccess::ask(entity, "add an impulse at a point", { .kind = MotionRequest::Kind::ImpulseAt, .value = impulse, .point = point });
}

auto teleport(Entity entity, const math::Float3& location, std::optional<math::Quat> rotation) -> bool
{
    constexpr std::string_view call{ "teleport" };
    auto* impl = SystemAccess::implOrWarn(entity, call);
    if (!impl)
        return false;
    if (impl->teleport(entity.registry(), entity, location, rotation))
        return true;
    SystemAccess::refuse(entity, call, impl->whyRefused(entity.registry(), entity));
    return false;
}

auto resizeCharacter(Entity entity, float radius, float height) -> bool
{
    constexpr std::string_view call{ "resize the character" };
    auto* impl = SystemAccess::implOrWarn(entity, call);
    if (!impl)
        return false;
    const auto fits = impl->resizeCharacter(entity.registry(), entity, radius, height);
    if (!fits)
        SystemAccess::refuse(entity, call, fits.error());
    return fits.value_or(false);
}

auto gravity(const world::Registry& registry) -> std::optional<math::Float3>
{
    const auto* impl = SystemAccess::impl(registry);
    if (!impl)
        return std::nullopt;
    return fromJolt(JPH::RVec3{ impl->physics.GetGravity() });
}

auto setGravity(world::Registry& registry, const math::Float3& gravity) -> bool
{
    auto* impl = SystemAccess::implOrWarn(registry);
    if (impl)
        impl->physics.SetGravity(toJolt(gravity));
    return impl != nullptr;
}

void PhysicsSystem::onBodyChanged(entt::registry&, entt::entity entity)
{
    if (begun())
        m_impl->pending.insert(entity);
}

void PhysicsSystem::onColliderDestroyed(entt::registry&, entt::entity entity)
{
    if (m_impl->removeBody(entity))
        m_impl->lost.insert(entity);
    m_impl->waiting.erase(entity);
    if (!m_impl->registry->has<CharacterController>(world::Entity{ entity })) // On a character it did nothing
        m_impl->requests.erase(entity);
}

void PhysicsSystem::onCharacterDestroyed(entt::registry&, entt::entity entity)
{
    m_impl->removeCharacter(entity);
    m_impl->requests.erase(entity);
    if (begun())
        m_impl->pending.insert(entity); // Its Collider, if any, makes a body now
}
}
