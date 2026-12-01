#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.physics;
import aegis.world;

namespace
{
using namespace aegis;
using physics::BoxShape;
using physics::Collider;
using physics::MotionType;
using physics::RigidBody;
using physics::SphereShape;

constexpr float STEP{ world::FixedStep::DEFAULT_STEP_SEC };

// A body that keeps its velocity: no damping, no gravity.
constexpr RigidBody FREE_BODY{ .mass = 2.0f, .linearDamping = 0.0f, .angularDamping = 0.0f, .gravityFactor = 0.0f };

// A playing world with physics.
struct Fixture
{
    world::World world;

    Fixture() { world.addSystem<physics::PhysicsSystem>(); }

    auto registry() -> world::Registry& { return world.registry(); }

    auto addBody(const math::Float3& location, std::optional<RigidBody> body, physics::ColliderShape shape = BoxShape{}) -> world::Entity
    {
        const auto entity = registry().create("Body", location);
        registry().add<Collider>(entity, Collider{ .shape = shape });
        if (body)
            registry().add<RigidBody>(entity, *body);
        return entity;
    }

    // Updates the world 'frames' times by one fixed step each.
    void run(int frames)
    {
        for (int frame = 0; frame < frames; ++frame)
            world.update(STEP);
    }

    auto location(world::Entity entity) -> math::Float3 { return registry().get<Transform>(entity).location; }
};

auto near(const math::Float3& a, const math::Float3& b, float tolerance) -> bool
{
    return math::length(a - b) <= tolerance;
}

// Every setter of the forces partition on the entity, each with a non-zero vector; true if any of them took.
auto anyTakes(world::Registry& registry, world::Entity entity) -> bool
{
    const math::Float3 v{ 1.0f, 2.0f, 3.0f };
    bool took = false;
    took |= physics::setLinearVelocity(registry, entity, v);
    took |= physics::setAngularVelocity(registry, entity, v);
    took |= physics::addForce(registry, entity, v);
    took |= physics::addTorque(registry, entity, v);
    took |= physics::addImpulse(registry, entity, v);
    took |= physics::addImpulseAt(registry, entity, v, v);
    took |= physics::linearVelocity(registry, entity).has_value();
    took |= physics::angularVelocity(registry, entity).has_value();
    return took;
}
}

TEST_SUITE("physics forces")
{
    TEST_CASE("an impulse moves a dynamic body by impulse over mass per second")
    {
        Fixture fixture;
        const auto body = fixture.addBody(math::Float3{ 0.0f }, FREE_BODY);
        fixture.world.begin();

        // 4 N s on 2 kg: 2 m/s along x, at once
        REQUIRE(physics::addImpulse(fixture.registry(), body, { 4.0f, 0.0f, 0.0f }));
        REQUIRE(physics::linearVelocity(fixture.registry(), body).has_value());
        CHECK(near(*physics::linearVelocity(fixture.registry(), body), { 2.0f, 0.0f, 0.0f }, 1.0e-5f));

        constexpr int FRAMES{ 60 };
        fixture.run(FRAMES);
        // At alpha 0 the Transform shows the step before the last.
        CHECK(near(fixture.location(body), { 2.0f * (FRAMES - 1) * STEP, 0.0f, 0.0f }, 1.0e-4f));
        CHECK(near(*physics::linearVelocity(fixture.registry(), body), { 2.0f, 0.0f, 0.0f }, 1.0e-5f));
    }

    TEST_CASE("an impulse off the center of mass spins the body too")
    {
        Fixture fixture;
        const auto ball = fixture.addBody(math::Float3{ 0.0f }, FREE_BODY, SphereShape{ .radius = 0.5f });
        fixture.world.begin();

        // Along the right axis at the top: it spins about the axis of up x right
        const auto top = math::world::up<float> * 0.5f;
        const auto impulse = math::world::right<float> * 1.0f;
        REQUIRE(physics::addImpulseAt(fixture.registry(), ball, impulse, top));

        CHECK(near(*physics::linearVelocity(fixture.registry(), ball), impulse / 2.0f, 1.0e-5f));
        // A solid sphere's inertia is 2/5 m r² = 0.2 kg m²; the angular impulse is r x J
        const auto expected = math::cross(top, impulse) / 0.2f;
        CHECK(near(*physics::angularVelocity(fixture.registry(), ball), expected, 1.0e-3f));
    }

    TEST_CASE("a force added once acts for one step only")
    {
        Fixture fixture;
        const auto body = fixture.addBody(math::Float3{ 0.0f }, FREE_BODY);
        fixture.world.begin();

        // 2 N on 2 kg for one step: 1 m/s² for STEP seconds
        REQUIRE(physics::addForce(fixture.registry(), body, { 0.0f, 2.0f, 0.0f }));
        CHECK(near(*physics::linearVelocity(fixture.registry(), body), math::Float3{ 0.0f }, 1.0e-6f)); // Not yet

        fixture.run(1);
        CHECK(near(*physics::linearVelocity(fixture.registry(), body), { 0.0f, STEP, 0.0f }, 1.0e-6f));
        fixture.run(10);
        CHECK(near(*physics::linearVelocity(fixture.registry(), body), { 0.0f, STEP, 0.0f }, 1.0e-6f));
    }

    TEST_CASE("forces added before a step add up, and a force each step keeps accelerating")
    {
        Fixture fixture;
        const auto body = fixture.addBody(math::Float3{ 0.0f }, FREE_BODY);
        fixture.world.begin();

        REQUIRE(physics::addForce(fixture.registry(), body, { 1.0f, 0.0f, 0.0f }));
        REQUIRE(physics::addForce(fixture.registry(), body, { 1.0f, 0.0f, 0.0f }));
        fixture.run(1);
        CHECK(near(*physics::linearVelocity(fixture.registry(), body), { STEP, 0.0f, 0.0f }, 1.0e-6f));

        for (int frame = 0; frame < 9; ++frame)
        {
            REQUIRE(physics::addForce(fixture.registry(), body, { 2.0f, 0.0f, 0.0f }));
            fixture.run(1);
        }
        CHECK(near(*physics::linearVelocity(fixture.registry(), body), { 10.0f * STEP, 0.0f, 0.0f }, 1.0e-5f));
    }

    TEST_CASE("a torque added once spins the body for one step")
    {
        Fixture fixture;
        const auto ball = fixture.addBody(math::Float3{ 0.0f }, FREE_BODY, SphereShape{ .radius = 0.5f });
        fixture.world.begin();

        // 1 N m on 0.2 kg m²: 5 rad/s² for one step
        REQUIRE(physics::addTorque(fixture.registry(), ball, math::world::up<float>));
        fixture.run(3);
        CHECK(near(*physics::angularVelocity(fixture.registry(), ball), math::world::up<float> * (5.0f * STEP), 1.0e-4f));
    }

    TEST_CASE("sets and reads a dynamic body's velocities")
    {
        Fixture fixture;
        const auto body = fixture.addBody(math::Float3{ 0.0f }, FREE_BODY);
        fixture.world.begin();

        REQUIRE(physics::setLinearVelocity(fixture.registry(), body, { 1.0f, -2.0f, 3.0f }));
        REQUIRE(physics::setAngularVelocity(fixture.registry(), body, { 0.0f, 0.0f, 2.0f }));
        CHECK(near(*physics::linearVelocity(fixture.registry(), body), { 1.0f, -2.0f, 3.0f }, 1.0e-6f));
        CHECK(near(*physics::angularVelocity(fixture.registry(), body), { 0.0f, 0.0f, 2.0f }, 1.0e-6f));

        // Replaces the velocity, unlike an impulse
        REQUIRE(physics::setLinearVelocity(fixture.registry(), body, { 0.0f, 1.0f, 0.0f }));
        CHECK(near(*physics::linearVelocity(fixture.registry(), body), { 0.0f, 1.0f, 0.0f }, 1.0e-6f));
    }

    TEST_CASE("wakes a sleeping body")
    {
        Fixture fixture;
        fixture.addBody({ 0.0f, 0.0f, -0.5f }, std::nullopt, BoxShape{ .halfExtents = { 10.0f, 10.0f, 0.5f } });
        const auto box = fixture.addBody({ 0.0f, 0.0f, 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(240); // Resting long enough to sleep
        const auto rested = fixture.location(box);

        SUBCASE("by an impulse")
        {
            REQUIRE(physics::addImpulse(fixture.registry(), box, math::world::up<float> * 5.0f));
        }
        SUBCASE("by a force")
        {
            REQUIRE(physics::addForce(fixture.registry(), box, math::world::up<float> * 1000.0f));
        }
        SUBCASE("by a velocity")
        {
            REQUIRE(physics::setLinearVelocity(fixture.registry(), box, math::world::up<float> * 5.0f));
        }
        fixture.run(5);
        CHECK(fixture.location(box).z > rested.z + 0.05f);
    }

    TEST_CASE("leaves static and kinematic bodies alone")
    {
        Fixture fixture;
        const auto stationary = fixture.addBody({ 0.0f, 0.0f, 0.0f }, std::nullopt);
        const auto kinematic = fixture.addBody({ 5.0f, 0.0f, 0.0f }, RigidBody{ .motionType = MotionType::Kinematic });
        fixture.world.begin();

        CHECK_FALSE(anyTakes(fixture.registry(), stationary));
        CHECK_FALSE(anyTakes(fixture.registry(), kinematic));
        fixture.run(10);
        CHECK(near(fixture.location(stationary), { 0.0f, 0.0f, 0.0f }, 1.0e-6f));
        CHECK(near(fixture.location(kinematic), { 5.0f, 0.0f, 0.0f }, 1.0e-6f));
    }

    TEST_CASE("does nothing before the world begins, without a body or without a PhysicsSystem")
    {
        Fixture fixture;
        const auto body = fixture.addBody(math::Float3{ 0.0f }, FREE_BODY);
        const auto bare = fixture.registry().create("Bare", math::Float3{ 0.0f });
        CHECK_FALSE(anyTakes(fixture.registry(), body));

        fixture.world.begin();
        CHECK_FALSE(anyTakes(fixture.registry(), bare));

        // A Collider added while playing gives the body at the next fixed step
        fixture.registry().add<Collider>(bare, Collider{});
        fixture.registry().add<RigidBody>(bare, FREE_BODY);
        CHECK_FALSE(anyTakes(fixture.registry(), bare));
        fixture.run(1);
        CHECK(physics::addImpulse(fixture.registry(), bare, { 1.0f, 0.0f, 0.0f }));

        world::World empty;
        const auto alone = empty.registry().create("Alone", math::Float3{ 0.0f });
        empty.registry().add<Collider>(alone, Collider{});
        empty.registry().add<RigidBody>(alone, FREE_BODY);
        empty.begin();
        CHECK_FALSE(anyTakes(empty.registry(), alone));
    }
}
