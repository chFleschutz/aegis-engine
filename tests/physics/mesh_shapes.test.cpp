#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.physics;
import aegis.world;

namespace
{
using namespace aegis;
using assets::AssetRef;
using assets::CollisionMesh;
using physics::BoxShape;
using physics::Collider;
using physics::ConvexShape;
using physics::MeshShape;
using physics::MotionType;
using physics::RigidBody;
using physics::SphereShape;

constexpr float STEP{ world::FixedStep::DEFAULT_STEP_SEC };

// A loaded collision mesh, as the asset library hands it out.
auto loaded(CollisionMesh mesh) -> AssetRef<CollisionMesh>
{
    return AssetRef<CollisionMesh>::ready(assets::AssetId::generate(), std::make_shared<CollisionMesh>(std::move(mesh)));
}

// Two triangles facing up: a square at z = 0, 'half' to each side of the origin.
auto floorMesh(float half = 10.0f) -> CollisionMesh
{
    return CollisionMesh{
        .positions = { { -half, -half, 0.0f }, { half, -half, 0.0f }, { half, half, 0.0f }, { -half, half, 0.0f } },
        .indices = { 0, 1, 2, 0, 2, 3 },
    };
}

// The eight corners of a cube of 1 m around the origin, with no triangles: a hull needs none.
auto cubeCorners() -> CollisionMesh
{
    CollisionMesh mesh;
    for (const float x : { -0.5f, 0.5f })
    {
        for (const float y : { -0.5f, 0.5f })
        {
            for (const float z : { -0.5f, 0.5f })
                mesh.positions.push_back({ x, y, z });
        }
    }
    return mesh;
}

// Keeps the warnings logged while it lives.
struct WarningCapture
{
    std::vector<std::string> warnings;

    WarningCapture()
    {
        log::setSink([this](const log::Message& message) {
            if (message.level == log::Level::Warn)
                warnings.emplace_back(message.text);
        });
    }
    WarningCapture(const WarningCapture&) = delete;
    auto operator=(const WarningCapture&) -> WarningCapture& = delete;
    ~WarningCapture() { log::setSink({}); }
};

// A playing world with the engine's order of systems: physics, then the transforms.
struct Fixture
{
    world::World world;

    Fixture()
    {
        world.addSystem<physics::PhysicsSystem>();
        world.addSystem<world::TransformSystem>();
    }

    auto registry() -> world::Registry& { return world.registry(); }
    auto system() -> physics::PhysicsSystem& { return *registry().context<physics::PhysicsSystem>(); }

    auto add(const std::string& name, const math::Float3& location, physics::ColliderShape shape, std::optional<RigidBody> body) -> world::Entity
    {
        const auto entity = registry().create(name, location);
        registry().add<Collider>(entity, Collider{ .shape = std::move(shape) });
        if (body)
            registry().add<RigidBody>(entity, *body);
        return entity;
    }

    void run(int frames)
    {
        for (int frame = 0; frame < frames; ++frame)
            world.update(STEP);
    }

    auto location(world::Entity entity) -> math::Float3 { return registry().get<Transform>(entity).location; }
};
}

TEST_SUITE("physics::mesh shapes")
{
    TEST_CASE("rests a sphere dropped on a two-triangle floor on top of it")
    {
        Fixture fixture;
        const auto floor = fixture.add("Floor", {}, MeshShape{ .mesh = loaded(floorMesh()) }, std::nullopt);
        const auto ball = fixture.add("Ball", { 1.0f, 2.0f, 3.0f }, SphereShape{ .radius = 0.5f }, RigidBody{});
        fixture.world.begin();
        CHECK(fixture.system().hasBody(floor));
        fixture.run(240);

        const auto rested = fixture.location(ball);
        CHECK(std::abs(rested.z - 0.5f) < 0.005f);
        CHECK(std::abs(rested.x - 1.0f) < 0.005f);
        CHECK(std::abs(rested.y - 2.0f) < 0.005f);
    }

    TEST_CASE("rests the convex hull of a cube's corners like a box of the same size")
    {
        Fixture fixture;
        fixture.add("Floor", { 0.0f, 0.0f, -0.5f }, BoxShape{ .halfExtents = { 10.0f, 10.0f, 0.5f } }, std::nullopt);
        const auto hull = fixture.add("Hull", { -2.0f, 0.0f, 3.0f }, ConvexShape{ .mesh = loaded(cubeCorners()) }, RigidBody{});
        const auto box = fixture.add("Box", { 2.0f, 0.0f, 3.0f }, BoxShape{ .halfExtents = math::Float3{ 0.5f } }, RigidBody{});
        fixture.world.begin();
        fixture.run(240);

        CHECK(std::abs(fixture.location(hull).z - 0.5f) < 0.005f);
        CHECK(std::abs(fixture.location(hull).z - fixture.location(box).z) < 0.005f);
        CHECK(std::abs(fixture.location(hull).x + 2.0f) < 0.005f);
        CHECK(fixture.registry().has<DynamicTag>(hull));
    }

    TEST_CASE("scales one mesh by each entity's global scale")
    {
        // Both hulls share the mesh, and with it its built shape.
        Fixture fixture;
        const auto corners = loaded(cubeCorners());
        // A floor of 2 m, scaled to 20 m
        const auto floor = fixture.add("Floor", {}, MeshShape{ .mesh = loaded(floorMesh(1.0f)) }, std::nullopt);
        fixture.registry().get<Transform>(floor).scale = math::Float3{ 10.0f, 10.0f, 1.0f };
        const auto small = fixture.add("Small", { -2.0f, 0.0f, 3.0f }, ConvexShape{ .mesh = corners }, RigidBody{});
        const auto large = fixture.add("Large", { 2.0f, 0.0f, 3.0f }, ConvexShape{ .mesh = corners }, RigidBody{});
        fixture.registry().get<Transform>(large).scale = math::Float3{ 2.0f };
        fixture.world.begin();
        fixture.run(240);

        CHECK(std::abs(fixture.location(small).z - 0.5f) < 0.005f);
        CHECK(std::abs(fixture.location(large).z - 1.0f) < 0.005f);
    }

    TEST_CASE("gives no body to a triangle mesh on a dynamic or kinematic body")
    {
        for (const auto motionType : { MotionType::Dynamic, MotionType::Kinematic })
        {
            CAPTURE(static_cast<int>(motionType));
            Fixture fixture;
            const auto entity = fixture.add("Rock", { 0.0f, 0.0f, 3.0f }, MeshShape{ .mesh = loaded(floorMesh()) }, RigidBody{ .motionType = motionType });
            WarningCapture capture;
            fixture.world.begin();
            fixture.run(10);
            CHECK_FALSE(fixture.system().hasBody(entity));
            CHECK(fixture.system().bodyCount() == 0);
            CHECK(fixture.location(entity).z == 3.0f);
            REQUIRE(capture.warnings.size() == 1);
            CHECK(capture.warnings.front().contains("'Rock'"));
        }
    }

    TEST_CASE("gives no body to a mesh shape without a usable mesh")
    {
        CollisionMesh pastTheEnd = floorMesh();
        pastTheEnd.indices.back() = 4;
        // Jolt builds no hull of points on one line
        const CollisionMesh line{ .positions = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f } } };

        Fixture fixture;
        const auto none = fixture.add("None", {}, MeshShape{}, std::nullopt);
        const auto pending = fixture.add("Pending", {}, ConvexShape{ .mesh = AssetRef<CollisionMesh>{ assets::AssetId::generate() } }, RigidBody{});
        const auto broken = fixture.add("Broken", {}, MeshShape{ .mesh = loaded(pastTheEnd) }, std::nullopt);
        const auto collinear = fixture.add("Collinear", {}, ConvexShape{ .mesh = loaded(line) }, RigidBody{});
        const auto noTriangles = fixture.add("NoTriangles", {}, MeshShape{ .mesh = loaded(cubeCorners()) }, std::nullopt);
        // A failed slot may still hold a value (a fallback); the system builds no shape of it.
        const auto failedSlot = std::make_shared<assets::AssetSlot<CollisionMesh>>(
            assets::AssetSlot<CollisionMesh>{ assets::AssetState::Failed, std::make_shared<CollisionMesh>(floorMesh()), "missing file" });
        const auto failed = fixture.add("Failed", {}, MeshShape{ .mesh = AssetRef<CollisionMesh>{ assets::AssetId::generate(), failedSlot } }, std::nullopt);
        WarningCapture capture;
        fixture.world.begin();

        CHECK(fixture.system().bodyCount() == 0);
        for (const auto entity : { none, pending, broken, collinear, noTriangles, failed })
            CHECK_FALSE(fixture.system().hasBody(entity));
        REQUIRE(capture.warnings.size() == 6);
        // In the order of the entities' StableIds, which are random
        CHECK(std::ranges::count_if(capture.warnings, [](const std::string& warning) { return warning.contains("'Failed'") && warning.contains("missing file"); }) == 1);
        for (const auto& warning : capture.warnings)
            CHECK(warning.contains("has no body"));
    }

    TEST_CASE("places a mesh shape at the collider's offset")
    {
        Fixture fixture;
        const auto floor = fixture.registry().create("Floor");
        fixture.registry().add<Collider>(floor, Collider{ .shape = MeshShape{ .mesh = loaded(floorMesh()) }, .offset = { 0.0f, 0.0f, 1.0f } });
        const auto ball = fixture.add("Ball", { 0.0f, 0.0f, 4.0f }, SphereShape{ .radius = 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(240);
        CHECK(std::abs(fixture.location(ball).z - 1.5f) < 0.005f);
    }

    TEST_CASE("gives a static collider its body on the step after its pending collision mesh fills")
    {
        Fixture fixture;
        AssetCache cache;
        constexpr assets::AssetId meshId{ 0x4d48 };
        const auto floor = fixture.add("Floor", {}, MeshShape{ .mesh = cache.reserve<CollisionMesh>(meshId) }, std::nullopt);
        WarningCapture capture;
        fixture.world.begin();
        fixture.run(3);
        CHECK_FALSE(fixture.system().hasBody(floor));
        CHECK(capture.warnings.empty()); // It waits, it is not given up on

        (void)cache.fill(meshId, std::make_shared<CollisionMesh>(floorMesh()));
        fixture.run(1);
        CHECK(fixture.system().hasBody(floor));
        CHECK(capture.warnings.empty());
    }
}
