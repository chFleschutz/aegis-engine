#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.physics;
import aegis.world;
import test_support;

namespace
{
using namespace aegis;
using physics::BoxShape;
using physics::CharacterController;
using physics::Collider;
using physics::CollisionLayers;
using physics::ContactBegin;
using physics::LayerMask;
using physics::RigidBody;

constexpr float STEP{ world::FixedStep::DEFAULT_STEP_SEC };

// Default (0), Player (1) and Debris (2), where Player and Debris pass through each other.
auto playerAndDebris() -> CollisionLayers
{
    CollisionLayers layers;
    REQUIRE(layers.add("Player"));
    REQUIRE(layers.add("Debris"));
    REQUIRE(layers.ignore("Player", "Debris"));
    return layers;
}

// A playing world with the engine's order of systems and the given layers, which keeps every ContactBegin it emits.
struct Fixture
{
    world::World world;
    std::vector<ContactBegin> begins;

    explicit Fixture(CollisionLayers layers = playerAndDebris())
    {
        world.addSystem<physics::PhysicsSystem>(std::move(layers));
        world.addSystem<world::TransformSystem>();
    }

    auto registry() -> world::Registry& { return world.registry(); }

    auto addBox(const math::Float3& location, const math::Float3& halfExtents, std::string layer, std::optional<RigidBody> body = std::nullopt) -> world::Entity
    {
        const auto entity = registry().create("Box", location);
        registry().add<Collider>(entity, Collider{ .shape = BoxShape{ .halfExtents = halfExtents }, .layer = std::move(layer) });
        if (body)
            registry().add<RigidBody>(entity, *body);
        return entity;
    }

    // A dynamic box that floats where it is, unless something pushes it.
    auto addFloatingBox(const math::Float3& location, std::string layer) -> world::Entity
    {
        return addBox(location, math::Float3{ 0.5f }, std::move(layer), RigidBody{ .gravityFactor = 0.0f });
    }

    auto location(world::Entity entity) -> math::Float3 { return registry().get<Transform>(entity).location; }

    void run(int frames)
    {
        for (int frame = 0; frame < frames; ++frame)
        {
            world.update(STEP);
            std::ranges::copy(registry().events().read<ContactBegin>(), std::back_inserter(begins));
        }
    }
};

using test_support::LogCapture;
}

TEST_SUITE("physics::CollisionLayers")
{
    TEST_CASE("has Default alone by default, which collides with itself")
    {
        const CollisionLayers layers;
        CHECK(layers.count() == 1);
        REQUIRE(layers.names().size() == 1);
        CHECK(layers.names()[0] == std::string{ CollisionLayers::DEFAULT_NAME });
        CHECK(layers.index("Default") == 0u);
        CHECK(layers.index("") == 0u);
        CHECK_FALSE(layers.index("Player").has_value());
        CHECK(layers.collides(0, 0));
        CHECK_FALSE(layers.collides(0, 1));
    }

    TEST_CASE("adds layers at the next index and refuses an empty name, a name taken or a 17th layer")
    {
        CollisionLayers layers;
        CHECK(layers.add("Player"));
        CHECK(layers.index("Player") == 1u);
        CHECK_FALSE(layers.add("Player"));
        CHECK_FALSE(layers.add("Default"));
        CHECK_FALSE(layers.add(""));
        for (int i = 2; i < 16; ++i)
            CHECK(layers.add(std::format("Layer{}", i)));
        CHECK(layers.count() == CollisionLayers::MAX_LAYERS);
        CHECK_FALSE(layers.add("Layer16"));
        CHECK(layers.collides(15, 1));
    }

    TEST_CASE("ignores a pair both ways and leaves the other pairs colliding")
    {
        auto layers = playerAndDebris();
        CHECK_FALSE(layers.collides(1, 2));
        CHECK_FALSE(layers.collides(2, 1));
        CHECK(layers.collides(1, 1));
        CHECK(layers.collides(2, 2));
        CHECK(layers.collides(0, 2));

        CHECK(layers.ignore("Debris", "Debris"));
        CHECK_FALSE(layers.collides(2, 2));
        CHECK(layers.collides(0, 2));
        CHECK_FALSE(layers.ignore("Debris", "Ghost"));
    }

    TEST_CASE("masks the named layers")
    {
        const auto layers = playerAndDebris();
        const auto mask = layers.mask({ "Default", "Debris" });
        REQUIRE(mask.has_value());
        CHECK(*mask == (LayerMask::of(0) | LayerMask::of(2)));
        CHECK(mask->contains(2));
        CHECK_FALSE(mask->contains(1));
        CHECK_FALSE(layers.mask({ "Ghost" }).has_value());
        CHECK(LayerMask::all().contains(15));
        CHECK_FALSE(LayerMask::all().contains(16));
        CHECK(LayerMask::of(16) == LayerMask{});
    }
}

TEST_SUITE("physics::PhysicsSystem collision layers")
{
    TEST_CASE("two dynamic bodies on layers that don't collide fall through each other")
    {
        Fixture fixture;
        const auto debris = fixture.addFloatingBox(math::Float3{ 0.0f }, "Debris");
        const auto player = fixture.addBox({ 0.0f, 0.0f, 2.0f }, math::Float3{ 0.5f }, "Player", RigidBody{});
        fixture.world.begin();
        fixture.run(90); // It falls about 4.4 m in 1.5 s: through the box below and on

        CHECK(fixture.location(player).z < -1.0f);
        CHECK(fixture.location(debris).z == doctest::Approx(0.0f));
        CHECK(fixture.begins.empty());
    }

    TEST_CASE("two bodies on layers that collide send a ContactBegin")
    {
        Fixture fixture;
        const auto lower = fixture.addFloatingBox(math::Float3{ 0.0f }, "Player");
        const auto upper = fixture.addBox({ 0.0f, 0.0f, 2.0f }, math::Float3{ 0.5f }, "Player", RigidBody{});
        fixture.world.begin();
        fixture.run(60);

        REQUIRE(fixture.begins.size() == 1);
        CHECK(fixture.begins.front().a == lower);
        CHECK(fixture.begins.front().b == upper);
    }

    TEST_CASE("a dynamic body falls through a static floor on a layer it ignores and lands on one it collides with")
    {
        Fixture fixture;
        fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 5.0f, 5.0f, 0.5f }, "Player");   // Top at z = 0
        fixture.addBox({ 0.0f, 0.0f, -10.5f }, { 5.0f, 5.0f, 0.5f }, "Default"); // Top at z = -10
        const auto box = fixture.addBox({ 0.0f, 0.0f, 1.0f }, math::Float3{ 0.5f }, "Debris", RigidBody{});
        fixture.world.begin();
        fixture.run(240);

        CHECK(fixture.location(box).z == doctest::Approx(-9.5f).epsilon(0.01));
    }

    TEST_CASE("an unknown layer name warns once and puts the body on Default")
    {
        Fixture fixture;
        const auto floor = fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 5.0f, 5.0f, 0.5f }, "Default");
        const auto box = fixture.addBox({ 0.0f, 0.0f, 1.0f }, math::Float3{ 0.5f }, "Ghost", RigidBody{});
        {
            LogCapture capture;
            fixture.world.begin();
            REQUIRE(capture.warnings.size() == 1);
            CHECK(capture.warnings.front().contains("'Ghost'"));
        }
        fixture.run(120);

        CHECK(fixture.location(box).z == doctest::Approx(0.5f).epsilon(0.01));
        REQUIRE(fixture.begins.size() == 1);
        CHECK(fixture.begins.front().a == floor);
    }

    TEST_CASE("a character walks on its layer: it falls through a floor on a layer it ignores")
    {
        Fixture fixture;
        fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 5.0f, 5.0f, 0.5f }, "Debris");
        const auto character = fixture.registry().create("Character", math::Float3{ 0.0f });
        fixture.registry().add<CharacterController>(character, CharacterController{ .layer = "Player" });
        fixture.world.begin();
        fixture.run(60);

        CHECK(fixture.location(character).z < -1.0f);
        CHECK(fixture.begins.empty());
    }

    TEST_CASE("the character's inner body is on its layer")
    {
        Fixture fixture;
        const auto character = fixture.registry().create("Character", math::Float3{ 0.0f });
        fixture.registry().add<CharacterController>(character, CharacterController{ .layer = "Player" });
        fixture.world.begin();

        const auto& layers = fixture.registry().context<physics::PhysicsSystem>()->collisionLayers();
        const auto hit = physics::raycast(fixture.registry(), { -3.0f, 0.0f, 1.0f }, math::world::right<float>, { .maxDistance = 10.0f, .layers = *layers.mask({ "Player" }) });
        REQUIRE(hit.has_value());
        CHECK(hit->entity == character);
        CHECK_FALSE(physics::raycast(fixture.registry(), { -3.0f, 0.0f, 1.0f }, math::world::right<float>, { .maxDistance = 10.0f, .layers = *layers.mask({ "Default", "Debris" }) }).has_value());
    }
}

TEST_SUITE("physics queries by layer")
{
    TEST_CASE("a masked ray cast skips the layers outside its mask")
    {
        Fixture fixture;
        const auto floor = fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 5.0f, 5.0f, 0.5f }, "");
        const auto debris = fixture.addBox({ 0.0f, 0.0f, 2.0f }, math::Float3{ 0.5f }, "Debris");
        fixture.world.begin();
        const auto& layers = fixture.registry().context<physics::PhysicsSystem>()->collisionLayers();

        const auto all = physics::raycast(fixture.registry(), { 0.0f, 0.0f, 5.0f }, -math::world::up<float>, { .maxDistance = 100.0f });
        REQUIRE(all.has_value());
        CHECK(all->entity == debris);

        const auto masked = physics::raycast(fixture.registry(), { 0.0f, 0.0f, 5.0f }, -math::world::up<float>, { .maxDistance = 100.0f, .layers = ~*layers.mask({ "Debris" }) });
        REQUIRE(masked.has_value());
        CHECK(masked->entity == floor);

        CHECK_FALSE(physics::raycast(fixture.registry(), { 0.0f, 0.0f, 5.0f }, -math::world::up<float>, { .maxDistance = 100.0f, .layers = *layers.mask({ "Player" }) }).has_value());
    }

    TEST_CASE("a filter by names meets the bodies on any of the named layers")
    {
        Fixture fixture;
        const Entity plain{ fixture.registry(), fixture.addBox({ 0.0f, 0.0f, 6.0f }, math::Float3{ 0.5f }, "") };
        const Entity debris{ fixture.registry(), fixture.addBox({ 0.0f, 0.0f, 4.0f }, math::Float3{ 0.5f }, "Debris") };
        const Entity player{ fixture.registry(), fixture.addBox({ 0.0f, 0.0f, 2.0f }, math::Float3{ 0.5f }, "Player") };
        fixture.world.begin();
        auto& registry = fixture.registry();
        const math::Float3 above{ 0.0f, 0.0f, 10.0f };
        const auto down = -math::world::up<float>;

        LogCapture capture;
        const auto ray = physics::raycast(registry, above, down, { .layers = { "Player", "Debris" } });
        REQUIRE(ray.has_value());
        CHECK(ray->entity == debris);
        const auto hits = physics::raycastAll(registry, above, down, { .ignore = debris, .layers = { "Player", "Debris" } });
        REQUIRE(hits.size() == 1);
        CHECK(hits.front().entity == player);
        const auto sphere = physics::sweepSphere(registry, above, 0.25f, down, { .layers = { "Player" } });
        REQUIRE(sphere.has_value());
        CHECK(sphere->entity == player);
        const auto capsule = physics::sweepCapsule(registry, above, { .radius = 0.25f, .height = 1.0f }, down, { .layers = { "Debris", "Player" } });
        REQUIRE(capsule.has_value());
        CHECK(capsule->entity == debris);

        const math::Float3 center{ 0.0f, 0.0f, 4.0f };
        CHECK(physics::overlapSphere(registry, center, 3.0f, { .layers = { "Default", "Player" } }) == std::vector{ plain, player });
        CHECK(physics::overlapBox(registry, center, math::Float3{ 3.0f }, math::Quat::identity(), { .layers = { "Debris", "Player" } }) == std::vector{ debris, player });
        CHECK(physics::overlapCapsule(registry, center, { .radius = 0.5f, .height = 6.0f }, { .ignore = player, .layers = { "Default", "Player" } }) == std::vector{ plain });
        CHECK(capture.warnings.empty());
    }

    TEST_CASE("an unknown layer name warns once per world and matches nothing, the other names still count")
    {
        for (int world = 0; world < 2; ++world) // Each world warns
        {
            Fixture fixture;
            fixture.addBox({ 0.0f, 0.0f, 2.0f }, math::Float3{ 0.5f }, "");
            const auto debris = fixture.addBox({ 0.0f, 0.0f, 0.0f }, math::Float3{ 0.5f }, "Debris");
            fixture.world.begin();
            auto& registry = fixture.registry();
            const math::Float3 above{ 0.0f, 0.0f, 10.0f };
            const auto down = -math::world::up<float>;

            LogCapture capture;
            for (int frame = 0; frame < 3; ++frame)
            {
                const auto hit = physics::raycast(registry, above, down, { .layers = { "Ghost", "Debris" } });
                REQUIRE(hit.has_value());
                CHECK(hit->entity == debris);
                CHECK_FALSE(physics::raycast(registry, above, down, { .layers = { "Ghost" } }).has_value());
                CHECK(physics::overlapSphere(registry, math::Float3{ 0.0f }, 5.0f, { .layers = { "Ghost" } }).empty());
            }
            REQUIRE(capture.warnings.size() == 1);
            CHECK(capture.warnings.front().contains("'Ghost'"));
        }
    }

    TEST_CASE("a filter is every layer by default, and holds a mask or as many names as a project has layers")
    {
        CHECK(physics::CastOptions{}.layers.mask() == LayerMask::all());
        CHECK(physics::OverlapOptions{ .layers = LayerMask::of(3) }.layers.mask() == LayerMask::of(3));

        const physics::LayerFilter filter{ "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15" };
        CHECK(filter.mask() == LayerMask{});
        REQUIRE(filter.names().size() == CollisionLayers::MAX_LAYERS);
        CHECK(filter.names().back().compare("15") == 0);
    }

    TEST_CASE("masked overlaps leave out the layers outside their mask")
    {
        Fixture fixture;
        const auto plain = fixture.addBox({ 1.0f, 0.0f, 0.0f }, math::Float3{ 0.25f }, "");
        const auto debris = fixture.addBox({ -1.0f, 0.0f, 0.0f }, math::Float3{ 0.25f }, "Debris");
        fixture.world.begin();
        const auto debrisOnly = LayerMask::of(2);

        CHECK(physics::overlapSphere(fixture.registry(), math::Float3{ 0.0f }, 2.0f).size() == 2);
        CHECK(physics::overlapSphere(fixture.registry(), math::Float3{ 0.0f }, 2.0f, { .layers = debrisOnly }) == std::vector{ Entity{ fixture.registry(), debris } });
        CHECK(physics::overlapBox(fixture.registry(), math::Float3{ 0.0f }, math::Float3{ 2.0f }, math::Quat::identity(), { .layers = ~debrisOnly }) == std::vector{ Entity{ fixture.registry(), plain } });
    }
}
