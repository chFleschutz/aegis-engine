#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.physics;
import aegis.world;

namespace
{
using namespace aegis;
using physics::BoxShape;
using physics::Collider;
using physics::RigidBody;
using physics::SphereShape;

// A playing world with physics and the given static and dynamic bodies.
struct Fixture
{
    world::World world;

    explicit Fixture(physics::CollisionLayers layers = {}) { world.addSystem<physics::PhysicsSystem>(std::move(layers)); }

    auto registry() -> world::Registry& { return world.registry(); }

    auto addBox(const math::Float3& location, const math::Float3& halfExtents, std::optional<RigidBody> body = std::nullopt) -> Entity
    {
        const Entity entity{ registry(), registry().create("Box", location) };
        registry().add<Collider>(entity, Collider{ .shape = BoxShape{ .halfExtents = halfExtents } });
        if (body)
            registry().add<RigidBody>(entity, *body);
        return entity;
    }

    auto addBall(const math::Float3& location, float radius) -> Entity
    {
        const Entity entity{ registry(), registry().create("Ball", location) };
        registry().add<Collider>(entity, Collider{ .shape = SphereShape{ .radius = radius } });
        return entity;
    }

    // One mesh with a square of 10 m to each side of the origin at each height: two triangles that face up.
    auto addFloorMesh(std::initializer_list<float> heights) -> Entity
    {
        auto mesh = std::make_shared<assets::CollisionMesh>();
        for (const float z : heights)
        {
            const auto first = static_cast<std::uint32_t>(mesh->positions.size());
            mesh->positions.append_range(std::array<math::Float3, 4>{ { { -10.0f, -10.0f, z }, { 10.0f, -10.0f, z }, { 10.0f, 10.0f, z }, { -10.0f, 10.0f, z } } });
            mesh->indices.append_range(std::array{ first, first + 1, first + 2, first, first + 2, first + 3 });
        }
        const Entity entity{ registry(), registry().create("Floor") };
        auto asset = assets::AssetRef<assets::CollisionMesh>::ready(assets::AssetId::generate(), std::move(mesh));
        registry().add<Collider>(entity, Collider{ .shape = physics::MeshShape{ .mesh = std::move(asset) } });
        return entity;
    }
};

auto near(const math::Float3& a, const math::Float3& b, float tolerance) -> bool
{
    return math::length(a - b) <= tolerance;
}

auto entitiesOf(const std::vector<physics::RayHit>& hits) -> std::vector<Entity>
{
    return hits | std::views::transform(&physics::RayHit::entity) | std::ranges::to<std::vector>();
}

auto sorted(std::vector<Entity> entities) -> std::vector<Entity>
{
    std::ranges::sort(entities, [](Entity a, Entity b) { return std::to_underlying(a.id().id()) < std::to_underlying(b.id().id()); });
    return entities;
}
}

TEST_SUITE("physics::raycast")
{
    TEST_CASE("hits a static box below at the distance to its top with its top's normal")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 1.0f, 2.0f, -0.5f }, { 2.0f, 2.0f, 0.5f }); // Top at z = 0
        fixture.world.begin();

        const auto hit = physics::raycast(fixture.registry(), { 1.5f, 2.5f, 5.0f }, { 0.0f, 0.0f, -2.0f }, { .maxDistance = 100.0f });
        REQUIRE(hit.has_value());
        CHECK(hit->entity == box);
        CHECK(hit->distance == doctest::Approx(5.0f).epsilon(1.0e-4));
        CHECK(near(hit->point, { 1.5f, 2.5f, 0.0f }, 1.0e-3f));
        CHECK(near(hit->normal, math::world::up<float>, 1.0e-4f));
    }

    TEST_CASE("misses a box beyond the maximum distance or behind the origin")
    {
        Fixture fixture;
        fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 2.0f, 2.0f, 0.5f });
        fixture.world.begin();

        CHECK_FALSE(physics::raycast(fixture.registry(), { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 4.9f }).has_value());
        CHECK_FALSE(physics::raycast(fixture.registry(), { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, 1.0f }, { .maxDistance = 100.0f }).has_value());
        CHECK_FALSE(physics::raycast(fixture.registry(), { 0.0f, 0.0f, 5.0f }, math::Float3{ 0.0f }, { .maxDistance = 100.0f }).has_value());
    }

    TEST_CASE("goes as far as a sweep without a maximum distance")
    {
        Fixture fixture;
        const auto box = fixture.addBox(math::Float3{ 0.0f }, math::Float3{ 1.0f });
        fixture.world.begin();

        const auto from = [](float distance) { return math::Float3{ 0.0f, 0.0f, distance + 1.0f }; };
        const auto down = -math::world::up<float>;
        const auto hit = physics::raycast(fixture.registry(), from(physics::MAX_SWEEP_DISTANCE - 10.0f), down);
        REQUIRE(hit.has_value());
        CHECK(hit->entity == box);
        CHECK_FALSE(physics::raycast(fixture.registry(), from(physics::MAX_SWEEP_DISTANCE + 10.0f), down).has_value());
        CHECK(physics::raycast(fixture.registry(), from(physics::MAX_SWEEP_DISTANCE + 10.0f), down, { .maxDistance = 20'000.0f }).has_value());
    }

    TEST_CASE("passes through the ignored entity to the body behind it")
    {
        Fixture fixture;
        const auto floor = fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 2.0f, 2.0f, 0.5f });
        const auto ball = fixture.addBall({ 0.0f, 0.0f, 2.0f }, 0.5f);
        fixture.world.begin();

        const auto first = physics::raycast(fixture.registry(), { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 100.0f });
        REQUIRE(first.has_value());
        CHECK(first->entity == ball);
        CHECK(first->distance == doctest::Approx(2.5f).epsilon(1.0e-4));

        const auto past = physics::raycast(fixture.registry(), { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 100.0f, .ignore = ball });
        REQUIRE(past.has_value());
        CHECK(past->entity == floor);
    }

    TEST_CASE("finds nothing before the world begins or without a PhysicsSystem")
    {
        Fixture fixture;
        fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 2.0f, 2.0f, 0.5f });
        CHECK_FALSE(physics::raycast(fixture.registry(), { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 100.0f }).has_value());

        world::World bare;
        CHECK_FALSE(physics::raycast(bare.registry(), { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 100.0f }).has_value());
        CHECK(physics::overlapSphere(bare.registry(), math::Float3{ 0.0f }, 10.0f).empty());
    }
}

TEST_SUITE("physics::raycastAll")
{
    TEST_CASE("gives every body along the ray once, nearest first")
    {
        Fixture fixture;
        const auto bottom = fixture.addBox({ 0.0f, 0.0f, 0.0f }, math::Float3{ 0.5f });
        const auto top = fixture.addBox({ 0.0f, 0.0f, 4.0f }, math::Float3{ 0.5f });
        const auto middle = fixture.addBox({ 0.0f, 0.0f, 2.0f }, math::Float3{ 0.5f });
        fixture.addBox({ 3.0f, 0.0f, 2.0f }, math::Float3{ 0.5f }); // Beside the ray
        fixture.world.begin();

        const math::Float3 origin{ 0.1f, 0.2f, 10.0f };
        const auto hits = physics::raycastAll(fixture.registry(), origin, { 0.0f, 0.0f, -3.0f }, { .maxDistance = 100.0f });
        REQUIRE(entitiesOf(hits) == std::vector{ top, middle, bottom });
        for (const auto& [hit, z] : std::views::zip(hits, std::array{ 4.5f, 2.5f, 0.5f }))
        {
            CHECK(hit.distance == doctest::Approx(10.0f - z).epsilon(1.0e-4));
            CHECK(near(hit.point, { 0.1f, 0.2f, z }, 1.0e-3f));
            CHECK(near(hit.normal, math::world::up<float>, 1.0e-4f));
        }

        CHECK(entitiesOf(physics::raycastAll(fixture.registry(), origin, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 100.0f, .ignore = middle })) == std::vector{ top, bottom });
        CHECK(entitiesOf(physics::raycastAll(fixture.registry(), origin, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 8.0f })) == std::vector{ top, middle });
        CHECK(physics::raycastAll(fixture.registry(), origin, math::Float3{ 0.0f }, { .maxDistance = 100.0f }).empty());
        CHECK(physics::raycastAll(fixture.registry(), origin, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 0.0f }).empty());
    }

    TEST_CASE("orders the bodies by where the ray hits them, and by entity at the same distance")
    {
        Fixture fixture;
        // The ray enters the ball's bounds first (at z = 2) but its surface only at z = 0.62, below the box beside it.
        const auto ball = fixture.addBall(math::Float3{ 0.0f }, 2.0f);
        const auto box = fixture.addBox({ 1.9f, 0.0f, 1.2f }, math::Float3{ 0.1f });
        const auto large = fixture.addBox({ 10.0f, 0.0f, 0.0f }, math::Float3{ 2.0f });
        const auto small = fixture.addBox({ 10.0f, 0.0f, 0.0f }, math::Float3{ 1.0f });
        const auto middle = fixture.addBox({ 10.0f, 0.0f, 0.0f }, math::Float3{ 1.5f });
        fixture.world.begin();

        CHECK(entitiesOf(physics::raycastAll(fixture.registry(), { 1.9f, 0.0f, 5.0f }, -math::world::up<float>, { .maxDistance = 5.0f })) == std::vector{ box, ball });

        const auto inside = physics::raycastAll(fixture.registry(), { 10.0f, 0.0f, 0.0f }, math::world::up<float>, { .maxDistance = 5.0f });
        CHECK(entitiesOf(inside) == sorted({ large, small, middle }));
        CHECK(std::ranges::all_of(inside, [](const physics::RayHit& hit) { return hit.distance == 0.0f; }));
    }

    TEST_CASE("gives a mesh the ray crosses twice once, at its nearest hit")
    {
        Fixture fixture;
        const auto floors = fixture.addFloorMesh({ 0.0f, 2.0f });
        fixture.world.begin();

        for (const float side : { 1.0f, -1.0f })
        {
            const auto hits = physics::raycastAll(fixture.registry(), { 1.0f, 2.0f, 1.0f + 4.0f * side }, math::world::up<float> * -side, { .maxDistance = 100.0f });
            REQUIRE(entitiesOf(hits) == std::vector{ floors });
            CHECK(hits.front().distance == doctest::Approx(3.0f).epsilon(1.0e-4));
        }
    }

    TEST_CASE("leaves out the bodies on the layers outside its mask")
    {
        physics::CollisionLayers layers;
        REQUIRE(layers.add("Debris"));
        Fixture fixture{ std::move(layers) };
        const auto top = fixture.addBox({ 0.0f, 0.0f, 4.0f }, math::Float3{ 0.5f });
        const auto debris = fixture.addBox({ 0.0f, 0.0f, 2.0f }, math::Float3{ 0.5f });
        fixture.registry().get<Collider>(debris).layer = "Debris";
        const auto bottom = fixture.addBox({ 0.0f, 0.0f, 0.0f }, math::Float3{ 0.5f });
        fixture.world.begin();
        const auto mask = *fixture.registry().context<physics::PhysicsSystem>()->collisionLayers().mask({ "Debris" });

        const math::Float3 origin{ 0.0f, 0.0f, 10.0f };
        CHECK(entitiesOf(physics::raycastAll(fixture.registry(), origin, -math::world::up<float>, { .maxDistance = 100.0f, .layers = ~mask })) == std::vector{ top, bottom });
        CHECK(entitiesOf(physics::raycastAll(fixture.registry(), origin, -math::world::up<float>, { .maxDistance = 100.0f, .layers = mask })) == std::vector{ debris });

        // A sweep and an overlap take the mask the same way.
        const auto swept = physics::sweepSphere(fixture.registry(), { 0.0f, 0.0f, 3.0f }, 0.25f, -math::world::up<float>, { .maxDistance = 100.0f, .layers = ~mask });
        REQUIRE(swept.has_value());
        CHECK(swept->entity == bottom);
        const auto capsule = physics::sweepCapsule(fixture.registry(), { 0.0f, 0.0f, 3.0f }, { .radius = 0.2f, .height = 0.6f }, -math::world::up<float>, { .maxDistance = 100.0f, .layers = ~mask });
        REQUIRE(capsule.has_value());
        CHECK(capsule->entity == bottom);
        CHECK(physics::overlapCapsule(fixture.registry(), { 0.0f, 0.0f, 2.0f }, { .radius = 0.25f, .height = 10.5f }, { .layers = mask }) == std::vector{ debris });
    }

    TEST_CASE("meets a mesh's triangles from behind, as raycast does")
    {
        Fixture fixture;
        const auto floor = fixture.addFloorMesh({ 2.0f });
        fixture.world.begin();

        const auto first = physics::raycast(fixture.registry(), { 1.0f, 2.0f, 0.0f }, math::world::up<float>, { .maxDistance = 10.0f });
        REQUIRE(first.has_value());
        CHECK(first->entity == floor);
        const auto hits = physics::raycastAll(fixture.registry(), { 1.0f, 2.0f, 0.0f }, math::world::up<float>, { .maxDistance = 10.0f });
        REQUIRE(entitiesOf(hits) == std::vector{ floor });
        CHECK(hits.front().distance == doctest::Approx(2.0f).epsilon(1.0e-4));
    }
}

TEST_SUITE("physics::sweepSphere and physics::sweepCapsule")
{
    TEST_CASE("a sphere swept down onto a box stops one radius above its top")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 1.0f, 2.0f, -0.5f }, { 2.0f, 2.0f, 0.5f }); // Top at z = 0
        fixture.world.begin();

        const auto hit = physics::sweepSphere(fixture.registry(), { 1.5f, 2.5f, 5.0f }, 0.25f, { 0.0f, 0.0f, -2.0f }, { .maxDistance = 100.0f });
        REQUIRE(hit.has_value());
        CHECK(hit->entity == box);
        CHECK(std::abs(hit->distance - 4.75f) < 1.0e-3f);
        CHECK(near(hit->point, { 1.5f, 2.5f, 0.0f }, 1.0e-3f));
        CHECK(near(hit->normal, math::world::up<float>, 1.0e-3f));

        CHECK_FALSE(physics::sweepSphere(fixture.registry(), { 1.5f, 2.5f, 5.0f }, 0.25f, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 4.7f }).has_value());
        CHECK_FALSE(physics::sweepSphere(fixture.registry(), { 1.5f, 2.5f, 5.0f }, 0.25f, { 0.0f, 0.0f, -1.0f }, { .maxDistance = 100.0f, .ignore = box }).has_value());
    }

    TEST_CASE("a sphere hits the edge of a box that a ray from the same origin misses")
    {
        Fixture fixture;
        const auto box = fixture.addBox(math::Float3{ 0.0f }, math::Float3{ 0.5f });
        fixture.world.begin();

        const math::Float3 origin{ 0.7f, 0.0f, 5.0f }; // 0.2 m beside the box
        CHECK_FALSE(physics::raycast(fixture.registry(), origin, -math::world::up<float>, { .maxDistance = 100.0f }).has_value());
        const auto hit = physics::sweepSphere(fixture.registry(), origin, 0.3f, -math::world::up<float>, { .maxDistance = 100.0f });
        REQUIRE(hit.has_value());
        CHECK(hit->entity == box);
        CHECK(near(hit->point, { 0.5f, 0.0f, 0.5f }, 1.0e-3f));
        CHECK(math::length(hit->normal) == doctest::Approx(1.0f).epsilon(1.0e-4));
        CHECK(hit->normal.x > 0.3f); // Toward the sphere: out and up from the edge
        CHECK(hit->normal.z > 0.3f);
    }

    TEST_CASE("an upright capsule swept sideways into a wall gives the wall's normal")
    {
        Fixture fixture;
        const auto wall = fixture.addBox({ 3.0f, 0.0f, 1.0f }, { 0.5f, 4.0f, 1.0f }); // Its face at x = 2.5, z from 0 to 2
        fixture.world.begin();

        const auto hit = physics::sweepCapsule(fixture.registry(), { 0.0f, 0.0f, 1.0f }, { .radius = 0.3f, .height = 1.8f }, math::world::right<float>, { .maxDistance = 10.0f });
        REQUIRE(hit.has_value());
        CHECK(hit->entity == wall);
        CHECK(std::abs(hit->distance - 2.2f) < 1.0e-3f);
        CHECK(near(hit->normal, -math::world::right<float>, 1.0e-3f));
        CHECK(std::abs(hit->point.x - 2.5f) < 1.0e-3f);

        // It stands along up: 0.9 m above its center it still meets the wall's top edge, a capsule lying down would not.
        CHECK(physics::sweepCapsule(fixture.registry(), { 0.0f, 0.0f, 2.7f }, { .radius = 0.3f, .height = 1.8f }, math::world::right<float>, { .maxDistance = 10.0f }).has_value());
        CHECK_FALSE(physics::sweepCapsule(fixture.registry(), { 0.0f, 0.0f, 3.0f }, { .radius = 0.3f, .height = 1.8f }, math::world::right<float>, { .maxDistance = 10.0f }).has_value());
    }

    TEST_CASE("a sweep that starts inside a body hits it at distance 0, whichever way it moves")
    {
        Fixture fixture;
        const auto box = fixture.addBox(math::Float3{ 0.0f }, math::Float3{ 1.0f });
        fixture.world.begin();

        for (const auto& direction : { math::world::up<float>, -math::world::up<float>, math::world::right<float> })
        {
            // The sphere's center is inside the box, nearest its top; the capsule's is above it
            const auto sphere = physics::sweepSphere(fixture.registry(), { 0.0f, 0.0f, 0.8f }, 0.25f, direction, { .maxDistance = 10.0f });
            REQUIRE(sphere.has_value());
            CHECK(sphere->entity == box);
            CHECK(sphere->distance == 0.0f);
            CHECK(near(sphere->normal, math::world::up<float>, 0.02f));
            const auto capsule = physics::sweepCapsule(fixture.registry(), { 0.0f, 0.0f, 1.5f }, { .radius = 0.25f, .height = 1.5f }, direction, { .maxDistance = 10.0f });
            REQUIRE(capsule.has_value());
            CHECK(capsule->entity == box);
            CHECK(capsule->distance == 0.0f);
            CHECK(near(capsule->normal, math::world::up<float>, 0.02f));
        }
    }

    TEST_CASE("meets a mesh's triangles from either side, with the normal toward the shape")
    {
        Fixture fixture;
        const auto floor = fixture.addFloorMesh({ 2.0f });
        fixture.world.begin();

        for (const float side : { 1.0f, -1.0f })
        {
            const auto toward = math::world::up<float> * -side;
            const math::Float3 start{ 1.0f, 2.0f, 2.0f + 3.0f * side };
            const auto sphere = physics::sweepSphere(fixture.registry(), start, 0.5f, toward, { .maxDistance = 10.0f });
            REQUIRE(sphere.has_value());
            CHECK(sphere->entity == floor);
            CHECK(std::abs(sphere->distance - 2.5f) < 1.0e-3f);
            CHECK(near(sphere->normal, -toward, 1.0e-3f));
            const auto capsule = physics::sweepCapsule(fixture.registry(), start, { .radius = 0.5f, .height = 2.0f }, toward, { .maxDistance = 10.0f });
            REQUIRE(capsule.has_value());
            CHECK(capsule->entity == floor);
            CHECK(std::abs(capsule->distance - 2.0f) < 1.0e-3f);
            CHECK(near(capsule->normal, -toward, 1.0e-3f));
        }
    }

    TEST_CASE("a sweep that starts overlapping a mesh gives the normal toward the shape, whichever way it moves")
    {
        Fixture fixture;
        fixture.addFloorMesh({ 0.0f });
        fixture.world.begin();

        for (const float side : { 1.0f, -1.0f })
        {
            for (const auto& direction : { math::world::up<float>, -math::world::up<float>, math::world::right<float> })
            {
                const auto sphere = physics::sweepSphere(fixture.registry(), { 1.0f, 2.0f, 0.4f * side }, 0.5f, direction, { .maxDistance = 10.0f });
                REQUIRE(sphere.has_value());
                CHECK(sphere->distance == 0.0f);
                CHECK(near(sphere->normal, math::world::up<float> * side, 0.02f));
                const auto capsule = physics::sweepCapsule(fixture.registry(), { 1.0f, 2.0f, 0.9f * side }, { .radius = 0.5f, .height = 2.0f }, direction, { .maxDistance = 10.0f });
                REQUIRE(capsule.has_value());
                CHECK(capsule->distance == 0.0f);
                CHECK(near(capsule->normal, math::world::up<float> * side, 0.02f));
            }
        }
    }

    TEST_CASE("a sweep that starts with its center on a mesh's triangle gives the triangle's normal")
    {
        Fixture fixture;
        fixture.addFloorMesh({ 0.0f });
        fixture.world.begin();

        for (const auto& direction : { math::world::up<float>, -math::world::up<float>, math::world::right<float> })
        {
            const auto sphere = physics::sweepSphere(fixture.registry(), { 1.0f, 2.0f, 0.0f }, 0.5f, direction, { .maxDistance = 10.0f });
            REQUIRE(sphere.has_value());
            CHECK(sphere->distance == 0.0f);
            CHECK(std::abs(sphere->normal.z) == doctest::Approx(1.0f).epsilon(1.0e-3));
            const auto capsule = physics::sweepCapsule(fixture.registry(), { 1.0f, 2.0f, 0.0f }, { .radius = 0.5f, .height = 2.0f }, direction, { .maxDistance = 10.0f });
            REQUIRE(capsule.has_value());
            CHECK(capsule->distance == 0.0f);
            CHECK(math::length(capsule->normal) == doctest::Approx(1.0f).epsilon(1.0e-3));
        }
    }

    TEST_CASE("very long and very short sweeps hit as others do")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 2.0f, 2.0f, 0.5f }); // Top at z = 0
        // A strip 0.1 m wide standing on edge: its near edge runs along Y at x = 20.
        auto mesh = std::make_shared<assets::CollisionMesh>(assets::CollisionMesh{
            .positions = { { 20.0f, -0.05f, 0.0f }, { 21.0f, -0.05f, 0.0f }, { 21.0f, 0.05f, 0.0f }, { 20.0f, 0.05f, 0.0f } },
            .indices = { 0, 1, 2, 0, 2, 3 },
        });
        const auto strip = fixture.registry().create("Strip");
        auto asset = assets::AssetRef<assets::CollisionMesh>::ready(assets::AssetId::generate(), std::move(mesh));
        fixture.registry().add<Collider>(strip, Collider{ .shape = physics::MeshShape{ .mesh = std::move(asset) } });
        const auto floor = fixture.addFloorMesh({ -20.0f });
        fixture.world.begin();

        for (const float distance : { 1.0e6f, std::numeric_limits<float>::max(), std::numeric_limits<float>::infinity() })
        {
            CAPTURE(distance);
            const auto sphere = physics::sweepSphere(fixture.registry(), { 0.0f, 0.0f, 5.0f }, 0.5f, -math::world::up<float>, { .maxDistance = distance });
            REQUIRE(sphere.has_value());
            CHECK(sphere->entity == box);
            CHECK(std::abs(sphere->distance - 4.5f) < 1.0e-2f);
            CHECK(near(sphere->point, math::Float3{ 0.0f }, 1.0e-2f));
            const auto capsule = physics::sweepCapsule(fixture.registry(), { 5.0f, 0.0f, 0.0f }, { .radius = 0.5f, .height = 2.0f }, -math::world::up<float>, { .maxDistance = distance });
            REQUIRE(capsule.has_value());
            CHECK(capsule->entity == floor);
            CHECK(std::abs(capsule->distance - 19.0f) < 1.0e-2f);
        }

        const auto touched = physics::sweepSphere(fixture.registry(), { 19.697f, 0.0f, 0.0f }, 0.3f, math::world::right<float>, { .maxDistance = 0.005f });
        REQUIRE(touched.has_value()); // 3 mm away
        CHECK(touched->entity == strip);
        CHECK(std::abs(touched->distance - 0.003f) < 1.0e-4f);
        CHECK_FALSE(physics::sweepSphere(fixture.registry(), { 19.69f, 0.0f, 0.0f }, 0.3f, math::world::right<float>, { .maxDistance = 0.005f }).has_value()); // 1 cm away
    }

    TEST_CASE("meets sensors and a character's inner body, as a ray does")
    {
        Fixture fixture;
        const auto sensor = fixture.addBox({ 2.0f, 0.0f, 1.0f }, math::Float3{ 0.5f });
        fixture.registry().get<Collider>(sensor).sensor = true;
        const auto character = fixture.registry().create("Character", math::Float3{ 5.0f, 0.0f, 0.0f });
        fixture.registry().add<physics::CharacterController>(character);
        fixture.world.begin();

        const math::Float3 origin{ 0.0f, 0.0f, 1.0f };
        const auto first = physics::sweepSphere(fixture.registry(), origin, 0.2f, math::world::right<float>, { .maxDistance = 10.0f });
        REQUIRE(first.has_value());
        CHECK(first->entity == sensor);
        const auto past = physics::sweepCapsule(fixture.registry(), origin, { .radius = 0.2f, .height = 0.8f }, math::world::right<float>, { .maxDistance = 10.0f, .ignore = sensor });
        REQUIRE(past.has_value());
        CHECK(past->entity == character);
        CHECK_FALSE(physics::sweepSphere(fixture.registry(), { 5.0f, 0.0f, 1.0f }, 0.2f, math::world::right<float>, { .maxDistance = 10.0f, .ignore = character }).has_value());
    }

    TEST_CASE("a zero direction or a size or distance not above zero hits nothing")
    {
        Fixture fixture;
        fixture.addBox(math::Float3{ 0.0f }, math::Float3{ 1.0f });
        fixture.world.begin();

        auto& registry = fixture.registry();
        const math::Float3 origin{ 0.0f, 0.0f, 5.0f };
        const auto down = -math::world::up<float>;
        CHECK_FALSE(physics::sweepSphere(registry, origin, 0.5f, math::Float3{ 0.0f }, { .maxDistance = 10.0f }).has_value());
        CHECK_FALSE(physics::sweepSphere(registry, origin, 0.5f, down, { .maxDistance = 0.0f }).has_value());
        CHECK_FALSE(physics::sweepSphere(registry, origin, 0.0f, down, { .maxDistance = 10.0f }).has_value());
        CHECK_FALSE(physics::sweepCapsule(registry, origin, { .radius = 0.5f, .height = 2.0f }, math::Float3{ 0.0f }, { .maxDistance = 10.0f }).has_value());
        CHECK_FALSE(physics::sweepCapsule(registry, origin, { .radius = 0.5f, .height = 2.0f }, down, { .maxDistance = -1.0f }).has_value());
        CHECK_FALSE(physics::sweepCapsule(registry, origin, { .radius = 0.0f, .height = 1.0f }, down, { .maxDistance = 10.0f }).has_value());
        CHECK_FALSE(physics::sweepCapsule(registry, origin, { .radius = 0.5f, .height = 1.0f }, down, { .maxDistance = 10.0f }).has_value());
        CHECK(physics::overlapCapsule(registry, math::Float3{ 0.0f }, { .radius = 0.0f, .height = 1.0f }).empty());
        CHECK(physics::overlapCapsule(registry, math::Float3{ 0.0f }, { .radius = 0.5f, .height = 1.0f }).empty());
    }

    TEST_CASE("the new queries find nothing before the world begins or without a PhysicsSystem")
    {
        Fixture fixture;
        fixture.addBox(math::Float3{ 0.0f }, math::Float3{ 1.0f });
        world::World bare;
        for (auto* registry : { &fixture.registry(), &bare.registry() })
        {
            const math::Float3 origin{ 0.0f, 0.0f, 5.0f };
            const auto down = -math::world::up<float>;
            CHECK(physics::raycastAll(*registry, origin, down, { .maxDistance = 10.0f }).empty());
            CHECK_FALSE(physics::sweepSphere(*registry, origin, 0.5f, down, { .maxDistance = 10.0f }).has_value());
            CHECK_FALSE(physics::sweepCapsule(*registry, origin, { .radius = 0.5f, .height = 2.0f }, down, { .maxDistance = 10.0f }).has_value());
            CHECK(physics::overlapCapsule(*registry, math::Float3{ 0.0f }, { .radius = 0.5f, .height = 2.0f }).empty());
        }
    }
}

TEST_SUITE("physics::overlapCapsule")
{
    TEST_CASE("finds the beam a standing capsule would touch and not the one above its top")
    {
        Fixture fixture;
        const auto low = fixture.addBox({ 0.0f, 0.0f, 1.6f }, { 0.1f, 2.0f, 0.1f });
        fixture.addBox({ 0.0f, 0.0f, 2.2f }, { 0.1f, 2.0f, 0.1f }); // Its underside is 0.3 m above the capsule's top
        const auto self = fixture.addBall({ 0.0f, 0.0f, 0.9f }, 0.2f);
        fixture.world.begin();

        // 1.8 m tall with its feet at z = 0
        const math::Float3 center{ 0.0f, 0.0f, 0.9f };
        CHECK(physics::overlapCapsule(fixture.registry(), center, { .radius = 0.3f, .height = 1.8f }) == sorted({ low, self }));
        CHECK(physics::overlapCapsule(fixture.registry(), center, { .radius = 0.3f, .height = 1.8f }, { .ignore = self }) == std::vector{ low });
        // Crouched to 1.2 m it fits under the low beam too
        CHECK(physics::overlapCapsule(fixture.registry(), { 0.0f, 0.0f, 0.6f }, { .radius = 0.3f, .height = 1.2f }, { .ignore = self }).empty());
    }
}

TEST_SUITE("physics::overlapSphere and physics::overlapBox")
{
    TEST_CASE("every overlap finds a mesh from either side of its triangles, as a sweep does")
    {
        Fixture fixture;
        const auto platform = fixture.addFloorMesh({ 0.0f }); // Faces up
        fixture.world.begin();

        for (const float side : { 1.0f, -1.0f })
        {
            const math::Float3 center{ 1.0f, 2.0f, 0.6f * side };
            CHECK(physics::overlapCapsule(fixture.registry(), center, { .radius = 0.3f, .height = 1.8f }) == std::vector{ platform });
            CHECK(physics::overlapSphere(fixture.registry(), center, 0.7f) == std::vector{ platform });
            CHECK(physics::overlapBox(fixture.registry(), center, math::Float3{ 0.7f }, math::Quat::identity()) == std::vector{ platform });
            CHECK(physics::overlapCapsule(fixture.registry(), center * 2.0f, { .radius = 0.3f, .height = 1.8f }).empty());
        }
    }

    TEST_CASE("finds exactly the bodies inside the volume")
    {
        Fixture fixture;
        const auto inside = fixture.addBox({ 1.0f, 0.0f, 0.0f }, math::Float3{ 0.25f });
        const auto across = fixture.addBall({ -2.0f, 0.0f, 0.0f }, 0.5f); // Reaches into the volume
        fixture.addBox({ 4.0f, 0.0f, 0.0f }, math::Float3{ 0.25f });      // Outside
        fixture.addBall({ 0.0f, 0.0f, 3.0f }, 0.5f);                      // Outside
        const auto dynamic = fixture.addBox({ 0.0f, 1.0f, 0.0f }, math::Float3{ 0.25f }, RigidBody{ .gravityFactor = 0.0f });
        fixture.world.begin();

        const auto expected = sorted({ inside, across, dynamic });
        CHECK(physics::overlapSphere(fixture.registry(), math::Float3{ 0.0f }, 2.0f) == expected);
        CHECK(physics::overlapBox(fixture.registry(), math::Float3{ 0.0f }, math::Float3{ 1.75f }, math::Quat::identity()) == expected);
    }

    TEST_CASE("turns the box by its rotation")
    {
        Fixture fixture;
        const auto ball = fixture.addBall({ 1.5f, 1.5f, 0.0f }, 0.1f);
        fixture.world.begin();

        // A long thin box along X misses the ball; turned an eighth around up it points through it.
        CHECK(physics::overlapBox(fixture.registry(), math::Float3{ 0.0f }, { 3.0f, 0.2f, 0.2f }, math::Quat::identity()).empty());
        const auto turned = math::Quat::fromAxisAngle(math::world::up<float>, std::numbers::pi_v<float> / 4.0f);
        CHECK(physics::overlapBox(fixture.registry(), math::Float3{ 0.0f }, { 3.0f, 0.2f, 0.2f }, turned) == std::vector{ ball });
    }

    TEST_CASE("leaves out the ignored entity")
    {
        Fixture fixture;
        const auto self = fixture.addBall(math::Float3{ 0.0f }, 0.5f);
        const auto other = fixture.addBall({ 1.0f, 0.0f, 0.0f }, 0.5f);
        fixture.world.begin();

        CHECK(physics::overlapSphere(fixture.registry(), math::Float3{ 0.0f }, 1.0f, { .ignore = self }) == std::vector{ other });
    }
}
