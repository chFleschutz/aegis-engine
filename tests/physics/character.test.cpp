#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.physics;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace
{
using namespace aegis;
using physics::BoxShape;
using physics::CharacterContact;
using physics::CharacterController;
using physics::CharacterGround;
using physics::Collider;
using physics::ContactBegin;
using physics::ContactEnd;
using physics::GroundState;
using physics::RigidBody;

constexpr float STEP{ world::FixedStep::DEFAULT_STEP_SEC };

// A playing world with the engine's order of systems, which keeps every contact event it emits.
struct Fixture
{
    world::World world;
    std::vector<ContactBegin> begins;
    std::vector<ContactEnd> ends;

    Fixture()
    {
        world.addSystem<physics::PhysicsSystem>();
        world.addSystem<world::TransformSystem>();
    }

    auto registry() -> world::Registry& { return world.registry(); }
    auto system() -> physics::PhysicsSystem& { return *registry().context<physics::PhysicsSystem>(); }

    auto addBox(const math::Float3& location, const math::Float3& halfExtents, std::optional<RigidBody> body = std::nullopt) -> world::Entity
    {
        const auto entity = registry().create("Box", location);
        registry().add<Collider>(entity, Collider{ .shape = BoxShape{ .halfExtents = halfExtents } });
        if (body)
            registry().add<RigidBody>(entity, *body);
        return entity;
    }

    // A static floor whose top is at z = 0.
    auto addFloor() -> world::Entity { return addBox({ 0.0f, 0.0f, -0.5f }, { 20.0f, 20.0f, 0.5f }); }

    // A character standing with its feet at 'feet'.
    auto addCharacter(const math::Float3& feet) -> world::Entity
    {
        const auto entity = registry().create("Character", feet);
        registry().add<CharacterController>(entity);
        return entity;
    }

    auto controller(world::Entity entity) -> CharacterController& { return registry().get<CharacterController>(entity); }
    auto location(world::Entity entity) -> math::Float3 { return registry().get<Transform>(entity).location; }
    // Its live velocity, which every character has once it is made.
    auto velocity(world::Entity entity) -> math::Float3
    {
        const auto velocity = physics::linearVelocity(Entity{ registry(), entity });
        REQUIRE(velocity.has_value());
        return *velocity;
    }
    // What it stands on, which every character has once it is made.
    auto ground(world::Entity entity) -> CharacterGround
    {
        const auto ground = physics::characterGround(Entity{ registry(), entity });
        REQUIRE(ground.has_value());
        CHECK(controller(entity).grounded == (ground->state == GroundState::OnGround));
        return *ground;
    }
    // Its contacts with 'other' in the last step.
    auto contactsWith(world::Entity entity, world::Entity other) -> std::vector<CharacterContact>
    {
        return physics::characterContacts(Entity{ registry(), entity }) | std::views::filter([other](const CharacterContact& c) { return c.entity == other; }) | std::ranges::to<std::vector>();
    }

    // Updates the world 'frames' times by one fixed step each and keeps the events it can read.
    void run(int frames)
    {
        for (int frame = 0; frame < frames; ++frame)
        {
            world.update(STEP);
            std::ranges::copy(registry().events().read<ContactBegin>(), std::back_inserter(begins));
            std::ranges::copy(registry().events().read<ContactEnd>(), std::back_inserter(ends));
        }
    }

    auto touches(world::Entity x, world::Entity y) const -> std::size_t
    {
        return static_cast<std::size_t>(std::ranges::count_if(begins, [x, y](const ContactBegin& c) { return (c.a == x && c.b == y) || (c.a == y && c.b == x); }));
    }
};

// Saves 'from' as a save game file, reads it back and restores it into 'to', which has no entities yet.
void saveAndRestore(world::World& from, world::World& to)
{
    reflect::TypeRegistry types;
    REQUIRE(world::registerComponents(types).has_value());
    REQUIRE(physics::registerComponents(types).has_value());
    auto saveGame = serialize::snapshot(from, types);
    REQUIRE(saveGame.has_value());
    auto parsed = serialize::parseSaveGame(serialize::writeSaveGame(*saveGame).value(), types);
    REQUIRE(parsed.has_value());
    REQUIRE(serialize::restore(to, types, *parsed).has_value());
}
}

TEST_SUITE("physics::CharacterController")
{
    TEST_CASE("falls onto the floor and stands on it, grounded")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto character = fixture.addCharacter({ 1.0f, 2.0f, 2.0f });
        fixture.world.begin();
        CHECK(fixture.system().hasCharacter(character));
        CHECK(fixture.registry().has<DynamicTag>(character));
        CHECK_FALSE(fixture.controller(character).grounded);

        fixture.run(180);
        CHECK(fixture.controller(character).grounded);
        const auto feet = fixture.location(character);
        CHECK(std::abs(feet.z) < 0.05f);
        CHECK(feet.x == doctest::Approx(1.0f).epsilon(1.0e-3));
        CHECK(feet.y == doctest::Approx(2.0f).epsilon(1.0e-3));

        // Standing on the floor is one contact, however long it stands
        CHECK(fixture.touches(character, floor) == 1);
        CHECK(fixture.ends.empty());
    }

    TEST_CASE("walks by its desired velocity and keeps its Transform's rotation")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        const auto turned = math::Quat::fromAxisAngle(math::world::up<float>, 1.0f);
        fixture.registry().get<Transform>(character).rotation = turned;
        fixture.world.begin();
        fixture.run(30);

        fixture.controller(character).desiredVelocity = { 0.0f, 2.0f, 0.0f };
        fixture.run(60);
        const auto feet = fixture.location(character);
        CHECK(feet.y == doctest::Approx(2.0f).epsilon(0.05));
        CHECK(std::abs(feet.x) < 1.0e-3f);
        CHECK(std::abs(feet.z) < 0.05f);
        CHECK(fixture.registry().get<Transform>(character).rotation == turned);
    }

    TEST_CASE("jumps by the vertical part of its desired velocity while grounded")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(30);
        REQUIRE(fixture.controller(character).grounded);

        fixture.controller(character).desiredVelocity = { 0.0f, 0.0f, 5.0f };
        fixture.run(1);
        fixture.controller(character).desiredVelocity = math::Float3{ 0.0f };
        fixture.run(20);
        // 5 m/s up against 9.81 m/s² down: about 1.2 m high after a third of a second
        CHECK(fixture.location(character).z > 0.8f);
        CHECK_FALSE(fixture.controller(character).grounded);

        fixture.run(120);
        CHECK(fixture.controller(character).grounded);
        CHECK(std::abs(fixture.location(character).z) < 0.05f);
    }

    TEST_CASE("rises again in the air once its velocity is set upward, while another falls on")
    {
        Fixture fixture;
        const auto jumper = fixture.addCharacter({ 0.0f, 0.0f, 20.0f });
        const auto faller = fixture.addCharacter({ 5.0f, 0.0f, 20.0f });
        fixture.world.begin();
        CHECK(fixture.velocity(jumper) == math::Float3{ 0.0f });
        fixture.run(30);
        const float before = fixture.location(jumper).z;
        CHECK(fixture.velocity(jumper).z == doctest::Approx(-9.81f * 30.0f * STEP).epsilon(0.01));

        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), jumper }, { 0.0f, 0.0f, 5.0f }));
        CHECK(fixture.velocity(jumper) == math::Float3{ 0.0f, 0.0f, 5.0f });
        fixture.run(20);
        CHECK(fixture.location(jumper).z > before + 0.5f);
        CHECK(fixture.velocity(jumper).z == doctest::Approx(5.0f - 9.81f * 20.0f * STEP).epsilon(0.01));
        CHECK(fixture.location(faller).z < before - 1.0f);
    }

    TEST_CASE("leaves the ground when its velocity is set upward, without a jump in its desired velocity")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(30);
        REQUIRE(fixture.controller(character).grounded);

        // Too slow to leave the ground: the step replaces all of it, the part across the up axis too
        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), character }, { 3.0f, 0.0f, 0.05f }));
        fixture.run(10);
        CHECK(fixture.controller(character).grounded);
        CHECK(math::length(fixture.location(character)) < 0.05f);

        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), character }, { 3.0f, 0.0f, 5.0f }));
        fixture.run(20);
        CHECK_FALSE(fixture.controller(character).grounded);
        CHECK(fixture.location(character).z > 0.8f);
        CHECK(std::abs(fixture.location(character).x) < 1.0e-3f);
    }

    TEST_CASE("holds its height in the air with a gravity factor of 0 and falls again with 1")
    {
        Fixture fixture;
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 10.0f });
        fixture.controller(character).gravityFactor = 0.0f;
        fixture.world.begin();
        fixture.run(60);
        CHECK(fixture.location(character).z == doctest::Approx(10.0f).epsilon(1.0e-5));

        fixture.controller(character).gravityFactor = 1.0f;
        fixture.run(60);
        CHECK(fixture.location(character).z < 6.0f);
    }

    TEST_CASE("has the velocity of its walk, without the part a wall or a steep slope stops")
    {
        Fixture fixture;
        fixture.addFloor();
        fixture.addBox({ 3.0f, 0.0f, 2.0f }, { 1.0f, 10.0f, 2.0f }); // A wall whose near face is at x = 2
        // A slope of 60 degrees up along -x, steeper than the character climbs
        const auto slope = fixture.addBox({ -4.0f, 0.0f, 0.0f }, { 3.0f, 10.0f, 1.0f });
        fixture.registry().get<Transform>(slope).rotation = math::Quat::fromAxisAngle(math::world::forward<float>, math::radians(60.0f));
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(30);
        CHECK(math::length(fixture.velocity(character)) < 0.01f);

        fixture.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
        fixture.run(30);
        CHECK(math::length(fixture.velocity(character) - math::Float3{ 2.0f, 0.0f, 0.0f }) < 0.01f);
        fixture.run(60);
        REQUIRE(fixture.location(character).x < 2.0f);
        CHECK(math::length(fixture.velocity(character)) < 0.01f);

        // At an angle it slides along the wall
        fixture.controller(character).desiredVelocity = { 2.0f, 1.0f, 0.0f };
        fixture.run(30);
        CHECK(math::length(fixture.velocity(character) - math::Float3{ 0.0f, 1.0f, 0.0f }) < 0.01f);

        fixture.controller(character).desiredVelocity = { -2.0f, 0.0f, 0.0f };
        fixture.run(30);
        CHECK(math::length(fixture.velocity(character) - math::Float3{ -2.0f, 0.0f, 0.0f }) < 0.01f);
        fixture.run(120);
        const auto stopped = fixture.location(character);
        fixture.run(10);
        REQUIRE(math::length(fixture.location(character) - stopped) < 0.01f);
        CHECK(math::length(fixture.velocity(character)) < 0.01f);
    }

    TEST_CASE("keeps its speed up a slope while its velocity is its next desired velocity, also through a save game")
    {
        Fixture original;
        // Ground that rises along x by 30 degrees through the origin
        const auto slope = original.addBox(math::Float3{ 0.0f }, { 20.0f, 5.0f, 0.5f });
        const float angle = math::radians(30.0f);
        original.registry().get<Transform>(slope).rotation = math::Quat::fromAxisAngle(math::world::forward<float>, -angle);
        const auto character = original.addCharacter({ 0.0f, 0.0f, 0.7f });
        original.world.begin();
        original.run(30);
        REQUIRE(original.controller(character).grounded);

        original.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
        for (int step = 0; step < 60; ++step)
        {
            original.run(1);
            const auto velocity = original.velocity(character);
            original.controller(character).desiredVelocity = { velocity.x, velocity.y, 0.0f };
        }
        REQUIRE(original.controller(character).grounded);
        CHECK(original.velocity(character).x == doctest::Approx(2.0f).epsilon(0.01));
        CHECK(original.velocity(character).z == doctest::Approx(2.0f * std::tan(angle)).epsilon(0.01));

        // Without its saved Jolt state it starts from the saved velocity, whose climb is no jump
        for (const bool withState : { true, false })
        {
            CAPTURE(withState);
            Fixture restored;
            saveAndRestore(original.world, restored.world);
            const auto copy = restored.registry().find(original.registry().get<StableId>(character));
            REQUIRE(copy);
            if (!withState)
                restored.controller(copy).physicsState.clear();
            restored.world.begin();
            CHECK(math::length(restored.velocity(copy) - original.velocity(character)) < 0.01f);
            // Its desired velocity isn't saved: it stands
            for (int step = 0; step < 10; ++step)
            {
                restored.run(1);
                CHECK(restored.controller(copy).grounded);
            }
        }
    }

    TEST_CASE("keeps the speed of its walk up a step, head-on and at an angle")
    {
        for (const float height : { 0.1f, 0.2f, 0.28f })
        {
            for (const auto& [speed, degrees] : { std::pair{ 4.0f, 0.0f }, { 4.0f, 10.0f }, { 4.0f, 45.0f }, { 4.0f, 70.0f }, { 2.0f, 0.0f }, { 2.0f, 45.0f }, { 9.0f, 0.0f }, { 9.0f, 45.0f } })
            {
                CAPTURE(height);
                CAPTURE(speed);
                CAPTURE(degrees);
                Fixture fixture;
                fixture.addFloor();
                fixture.addBox({ 11.0f, 0.0f, 0.5f * height }, { 10.0f, 19.0f, 0.5f * height }); // Its near face at x = 1
                const auto character = fixture.addCharacter({ 0.6f, 0.0f, 0.0f });
                fixture.world.begin();
                fixture.run(30);

                const float angle = math::radians(degrees);
                const auto walk = math::Float3{ std::cos(angle), std::sin(angle), 0.0f } * speed;
                fixture.controller(character).desiredVelocity = walk;
                float largestLoss = 0.0f;
                for (int frame = 0; frame < 100; ++frame)
                {
                    fixture.run(1);
                    const auto velocity = fixture.velocity(character);
                    largestLoss = std::max(largestLoss, math::length(math::Float3{ velocity.x, velocity.y, 0.0f } - walk));
                }
                CHECK(largestLoss < 0.01f);
                CHECK(fixture.location(character).z == doctest::Approx(height).epsilon(0.05));
            }
        }
    }

    TEST_CASE("loses the speed into a steep bank beside the ramp it walks up")
    {
        Fixture fixture;
        const auto rampRotation = math::Quat::fromAxisAngle(math::world::forward<float>, -math::radians(30.0f)); // Rises along x
        const auto bankRotation = rampRotation * math::Quat::fromAxisAngle(math::world::right<float>, math::radians(60.0f));
        const auto ramp = fixture.addBox(math::Float3{ 0.0f }, { 20.0f, 5.0f, 0.5f });
        fixture.registry().get<Transform>(ramp).rotation = rampRotation;
        const auto bank = fixture.addBox({ 0.0f, 2.0f, 0.0f }, { 20.0f, 5.0f, 0.5f }); // Its top faces -y and up
        fixture.registry().get<Transform>(bank).rotation = bankRotation;
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 0.7f });
        fixture.world.begin();
        fixture.run(30);

        fixture.controller(character).desiredVelocity = { 2.0f, 2.0f, 0.0f };
        fixture.run(60);
        const auto top = bankRotation * math::world::up<float>;
        const auto away = math::normalize(math::Float3{ top.x, top.y, 0.0f });
        const auto before = fixture.location(character);
        float fastestInto = 0.0f;
        for (int frame = 0; frame < 120; ++frame)
        {
            fixture.run(1);
            fastestInto = std::max(fastestInto, -math::dot(fixture.velocity(character), away));
        }
        REQUIRE(fixture.location(character).z > before.z + 0.5f);
        REQUIRE(std::abs(math::dot(fixture.location(character) - before, top)) < 0.01f); // It slid along the bank
        CHECK(fastestInto < 0.01f);
    }

    TEST_CASE("has no velocity where a slope it can walk up runs under a ceiling")
    {
        Fixture fixture;
        const auto slope = fixture.addBox(math::Float3{ 0.0f }, { 20.0f, 5.0f, 0.5f });
        fixture.registry().get<Transform>(slope).rotation = math::Quat::fromAxisAngle(math::world::forward<float>, -math::radians(30.0f));
        fixture.addBox({ 0.0f, 0.0f, 4.0f }, { 20.0f, 5.0f, 0.5f }); // Its underside at z = 3.5
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 0.7f });
        fixture.world.begin();
        fixture.run(30);
        fixture.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
        fixture.run(150);
        const auto stopped = fixture.location(character);
        fixture.run(10);
        REQUIRE(math::length(fixture.location(character) - stopped) < 0.01f);
        CHECK(math::length(fixture.velocity(character)) < 0.05f);
    }

    TEST_CASE("has the velocity of the lift that carries it")
    {
        Fixture fixture;
        const auto lift = fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 2.0f, 2.0f, 0.5f }, RigidBody{ .motionType = physics::MotionType::Kinematic });
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(30);
        for (int step = 0; step < 60; ++step)
        {
            fixture.registry().get<Transform>(lift).location.z += STEP; // 1 m/s
            fixture.run(1);
        }
        CHECK(fixture.controller(character).grounded);
        CHECK(math::length(fixture.velocity(character) - math::world::up<float>) < 0.05f);
    }

    TEST_CASE("takes only a linear velocity, and only once the world began")
    {
        Fixture fixture;
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 10.0f });
        const auto neither = fixture.registry().create("Neither");
        const math::Float3 v{ 1.0f, 2.0f, 3.0f };
        CHECK_FALSE(physics::linearVelocity(Entity{ fixture.registry(), character }).has_value());
        CHECK_FALSE(physics::setLinearVelocity(Entity{ fixture.registry(), character }, v));

        fixture.world.begin();
        CHECK(physics::setLinearVelocity(Entity{ fixture.registry(), character }, v));
        CHECK_FALSE(physics::linearVelocity(Entity{ fixture.registry(), neither }).has_value());
        CHECK_FALSE(physics::setLinearVelocity(Entity{ fixture.registry(), neither }, v));
        CHECK_FALSE(physics::angularVelocity(Entity{ fixture.registry(), character }).has_value());
        CHECK_FALSE(physics::setAngularVelocity(Entity{ fixture.registry(), character }, v));
        CHECK_FALSE(physics::addForce(Entity{ fixture.registry(), character }, v));
        CHECK_FALSE(physics::addTorque(Entity{ fixture.registry(), character }, v));
        CHECK_FALSE(physics::addImpulse(Entity{ fixture.registry(), character }, v));
        CHECK_FALSE(physics::addImpulseAt(Entity{ fixture.registry(), character }, v, v));

        // One that comes while the world plays is made at the next fixed step, and has a velocity from then on
        const auto late = fixture.addCharacter({ 5.0f, 0.0f, 10.0f });
        CHECK_FALSE(physics::linearVelocity(Entity{ fixture.registry(), late }).has_value());
        fixture.run(1);
        CHECK(physics::linearVelocity(Entity{ fixture.registry(), late }).has_value());
    }

    TEST_CASE("pushes a dynamic box it walks into")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        const auto box = fixture.addBox({ 2.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{ .mass = 10.0f });
        fixture.world.begin();
        fixture.run(30);

        fixture.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
        fixture.run(120);

        CHECK(fixture.location(box).x > 3.0f);
        CHECK(fixture.location(character).x > 2.0f);
        CHECK(fixture.touches(character, box) >= 1);
    }

    TEST_CASE("climbs a step lower than its step height and stops at a higher one")
    {
        for (const float step : { 0.2f, 0.28f, 0.5f })
        {
            CAPTURE(step);
            Fixture fixture;
            fixture.addFloor();
            fixture.addBox({ 3.0f, 0.0f, 0.5f * step }, { 2.0f, 5.0f, 0.5f * step }); // Its near face at x = 1
            const auto character = fixture.addCharacter(math::Float3{ 0.0f });
            REQUIRE(fixture.controller(character).stepHeight == doctest::Approx(0.3f));
            fixture.world.begin();
            fixture.run(30);

            fixture.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
            float fastestClimb = 0.0f;
            for (int frame = 0; frame < 90; ++frame)
            {
                fixture.run(1);
                fastestClimb = std::max(fastestClimb, fixture.velocity(character).z);
            }
            CHECK(fastestClimb < 2.5f); // The step's edge makes no jump of it: at most as steep as maxSlope

            const auto feet = fixture.location(character);
            if (step < fixture.controller(character).stepHeight)
            {
                CHECK(feet.x > 2.0f);
                CHECK(feet.z == doctest::Approx(step).epsilon(0.05));
                CHECK(fixture.controller(character).grounded);
            }
            else
            {
                CHECK(feet.x < 1.0f);
                CHECK(std::abs(feet.z) < 0.05f);
            }
        }
    }

    TEST_CASE("walks through a static sensor, which sends begin then end")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto sensor = fixture.addBox({ 0.0f, 0.0f, 1.0f }, math::Float3{ 0.5f, 2.0f, 1.0f });
        fixture.registry().get<Collider>(sensor).sensor = true;
        const auto character = fixture.addCharacter({ -3.0f, 0.0f, 0.0f });
        fixture.world.begin();
        fixture.run(30);
        REQUIRE(fixture.touches(character, sensor) == 0);

        // 6 m along X at 2 m/s: into the sensor (x = -0.5) after about 1.1 s, out of it (x = 0.5) after about 1.9 s.
        fixture.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
        fixture.run(80);
        REQUIRE(std::abs(fixture.location(character).x) < 0.5f);
        CHECK(fixture.velocity(character).x == doctest::Approx(2.0f).epsilon(0.01)); // Nor slowed in it
        // Nor when it looks for its contacts anew, as after a save game without its Jolt state
        Fixture restored;
        saveAndRestore(fixture.world, restored.world);
        const auto copy = restored.registry().find(fixture.registry().get<StableId>(character));
        REQUIRE(copy);
        restored.controller(copy).physicsState.clear();
        restored.world.begin();
        CHECK(restored.velocity(copy).x == doctest::Approx(2.0f).epsilon(0.01));
        fixture.run(100);

        CHECK(fixture.touches(character, sensor) == 1);
        CHECK(std::ranges::count_if(fixture.ends, [&](const ContactEnd& c) { return (c.a == character && c.b == sensor) || (c.a == sensor && c.b == character); }) == 1);
        CHECK(fixture.location(character).x > 2.5f); // Not stopped at it
    }

    TEST_CASE("is found by ray casts through its inner body and lands boxes on its head")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        const auto box = fixture.addBox({ 0.0f, 0.0f, 3.0f }, math::Float3{ 0.25f }, RigidBody{});
        fixture.world.begin();
        for (int step = 0; step < 120; ++step)
        {
            fixture.run(1);
            CHECK(math::length(fixture.velocity(character)) < 0.05f); // The floor holds it, whatever lands on it
        }

        // The box rests on top of the 1.8 m capsule instead of falling through it
        CHECK(fixture.location(box).z == doctest::Approx(1.8f + 0.25f).epsilon(0.02));
        CHECK(fixture.touches(character, box) == 1);

        const auto hit = physics::raycast(fixture.registry(), { -3.0f, 0.0f, 1.0f }, math::world::right<float>, { .maxDistance = 10.0f });
        REQUIRE(hit.has_value());
        CHECK(hit->entity == character);
        CHECK(hit->distance == doctest::Approx(3.0f - 0.3f).epsilon(0.01));
        const auto past = physics::raycast(fixture.registry(), { 0.0f, 0.0f, 1.0f }, -math::world::up<float>, { .maxDistance = 10.0f, .ignore = character });
        REQUIRE(past.has_value());
        CHECK(past->entity == floor);
    }

    TEST_CASE("makes an entity with a CharacterController and a Collider a character, with no body")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 1.0f });
        fixture.registry().add<Collider>(character);
        fixture.registry().add<RigidBody>(character);
        fixture.world.begin();

        CHECK(fixture.system().hasCharacter(character));
        CHECK_FALSE(fixture.system().hasBody(character));
        CHECK(fixture.system().bodyCount() == 1); // The floor

        // Without its CharacterController it becomes the body of its Collider
        fixture.registry().remove<CharacterController>(character);
        CHECK_FALSE(fixture.system().hasCharacter(character));
        fixture.run(1);
        CHECK(fixture.system().hasBody(character));
    }

    TEST_CASE("keeps walking when a Collider comes or goes on it while it plays")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(30);
        fixture.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
        fixture.run(30);

        fixture.registry().add<Collider>(character);
        fixture.run(15);
        fixture.registry().remove<Collider>(character);
        fixture.run(15);

        CHECK(fixture.system().hasCharacter(character));
        CHECK_FALSE(fixture.system().hasBody(character));
        CHECK(fixture.location(character).x == doctest::Approx(2.0f).epsilon(0.05)); // A second at 2 m/s, never stopped
        CHECK(fixture.touches(character, floor) == 1);
        CHECK(fixture.ends.empty());
    }

    TEST_CASE("keeps falling at its speed through a save game")
    {
        Fixture original;
        const auto character = original.addCharacter({ 0.0f, 0.0f, 20.0f });
        original.world.begin();
        original.run(30);

        Fixture restored;
        saveAndRestore(original.world, restored.world);
        CHECK(original.controller(character).saved.velocity.z < -3.0f);
        const auto copy = restored.registry().find(original.registry().get<StableId>(character));
        REQUIRE(copy);
        restored.world.begin();
        CHECK(restored.system().hasCharacter(copy));
        CHECK_FALSE(restored.controller(copy).saved.set);
        CHECK(restored.velocity(copy) == original.velocity(character));
        original.run(60);
        restored.run(60);

        const auto feet = restored.location(copy);
        CHECK(math::length(feet - original.location(character)) < 1.0e-3f);
        CHECK(feet.z < 10.0f); // It fell on, from where it was
    }

    TEST_CASE("stands on after a save game restored while it stood")
    {
        Fixture original;
        original.addFloor();
        const auto character = original.addCharacter({ 1.0f, 0.0f, 0.5f });
        original.world.begin();
        original.run(120);
        REQUIRE(original.controller(character).grounded);

        Fixture restored;
        saveAndRestore(original.world, restored.world);
        const auto copy = restored.registry().find(original.registry().get<StableId>(character));
        REQUIRE(copy);
        restored.world.begin();
        CHECK(restored.controller(copy).grounded); // Found its ground before its first step
        CHECK(restored.velocity(copy) == original.velocity(character));
        for (int step = 0; step < 60; ++step)
        {
            restored.run(1);
            CHECK(restored.controller(copy).grounded);
        }
        const auto feet = restored.location(copy);
        CHECK(std::abs(feet.z) < 0.05f);
        CHECK(math::length(feet - original.location(character)) < 1.0e-3f);
    }

    TEST_CASE("pushes a box on after a save game exactly as the saved character")
    {
        Fixture original;
        // A body made and gone before the others shifts the IDs Jolt gives them, as in the physics_system tests
        const auto gone = original.addBox({ 8.0f, 8.0f, 0.5f }, math::Float3{ 0.5f });
        original.addFloor();
        const auto character = original.addCharacter(math::Float3{ 0.0f });
        const auto box = original.addBox({ 1.2f, 0.2f, 0.5f }, math::Float3{ 0.5f }, RigidBody{ .mass = 10.0f });
        original.addBox({ 2.3f, -0.1f, 0.5f }, math::Float3{ 0.5f }, RigidBody{ .mass = 10.0f }); // Which the first pushes
        original.world.begin();
        original.registry().destroyKeepingChildren(gone);
        original.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
        original.run(40); // Saved mid-push

        Fixture restored;
        saveAndRestore(original.world, restored.world);
        const auto characterCopy = restored.registry().find(original.registry().get<StableId>(character));
        const auto boxCopy = restored.registry().find(original.registry().get<StableId>(box));
        REQUIRE(characterCopy);
        REQUIRE(boxCopy);
        restored.world.begin();
        restored.controller(characterCopy).desiredVelocity = original.controller(character).desiredVelocity; // Not saved
        original.run(60);
        restored.run(60);

        CHECK(original.location(box).x > 2.0f);
        const auto expectedBox = original.location(box);
        const auto restoredBox = restored.location(boxCopy);
        CHECK(restoredBox.x == expectedBox.x);
        CHECK(restoredBox.y == expectedBox.y);
        CHECK(restoredBox.z == expectedBox.z);
        const auto expectedFeet = original.location(character);
        const auto restoredFeet = restored.location(characterCopy);
        CHECK(restoredFeet.x == expectedFeet.x);
        CHECK(restoredFeet.y == expectedFeet.y);
        CHECK(restoredFeet.z == expectedFeet.z);
    }

    TEST_CASE("falls touching nothing, then stands on the floor it lands on")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto character = fixture.addCharacter({ 1.0f, 2.0f, 2.0f });
        fixture.world.begin();
        CHECK(fixture.ground(character).state == GroundState::InAir); // Before its first step

        fixture.run(10);
        const auto air = fixture.ground(character);
        CHECK(air.state == GroundState::InAir);
        CHECK(air.normal == math::Float3{ 0.0f });
        CHECK(air.velocity == math::Float3{ 0.0f });
        CHECK_FALSE(air.entity);
        CHECK(physics::characterContacts(Entity{ fixture.registry(), character }).empty());

        fixture.run(120);
        const auto ground = fixture.ground(character);
        CHECK(ground.state == GroundState::OnGround);
        CHECK(math::length(ground.normal - math::world::up<float>) < 1.0e-3f);
        CHECK(ground.velocity == math::Float3{ 0.0f });
        CHECK(ground.entity == floor);
        const auto contacts = physics::characterContacts(Entity{ fixture.registry(), character });
        REQUIRE(contacts.size() == 1);
        CHECK(contacts[0].entity == floor);
        CHECK(math::length(contacts[0].normal - math::world::up<float>) < 1.0e-3f);
        CHECK(math::length(contacts[0].point - math::Float3{ 1.0f, 2.0f, 0.0f }) < 0.05f);
    }

    TEST_CASE("slides down a slope past its limit, on steep ground with the slope's normal")
    {
        Fixture fixture;
        const auto slope = fixture.addBox(math::Float3{ 0.0f }, { 20.0f, 5.0f, 0.5f });
        const auto rotation = math::Quat::fromAxisAngle(math::world::forward<float>, math::radians(60.0f));
        fixture.registry().get<Transform>(slope).rotation = rotation;
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 1.5f });
        fixture.world.begin();
        fixture.run(45);

        const auto ground = fixture.ground(character);
        CHECK(ground.state == GroundState::OnSteepGround);
        CHECK_FALSE(fixture.controller(character).grounded);
        CHECK(math::length(ground.normal - rotation * math::world::up<float>) < 1.0e-3f);
        CHECK(ground.entity == slope);
    }

    TEST_CASE("knows the velocity of the platform that carries it sideways")
    {
        Fixture fixture;
        const auto platform = fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 2.0f, 2.0f, 0.5f }, RigidBody{ .motionType = physics::MotionType::Kinematic });
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(30);
        CHECK(math::length(fixture.ground(character).velocity) < 1.0e-3f);

        const math::Float3 velocity{ 1.5f, 0.5f, 0.0f };
        for (int step = 0; step < 60; ++step)
        {
            fixture.registry().get<Transform>(platform).location += velocity * STEP;
            // It walks on by its last velocity over the ground, which is none: the platform must not speed it up
            const auto over = fixture.velocity(character) - fixture.ground(character).velocity;
            fixture.controller(character).desiredVelocity = { over.x, over.y, 0.0f };
            fixture.run(1);
        }
        const auto ground = fixture.ground(character);
        CHECK(ground.state == GroundState::OnGround);
        CHECK(ground.entity == platform);
        CHECK(math::length(ground.velocity - velocity) < 0.01f);
        CHECK(math::length(fixture.velocity(character) - velocity) < 0.01f);
    }

    TEST_CASE("touches the wall it walks into beside the floor, until it walks away")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto wall = fixture.addBox({ 3.0f, 0.0f, 2.0f }, { 1.0f, 10.0f, 2.0f }); // Its near face at x = 2
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(30);
        CHECK(fixture.contactsWith(character, wall).empty());

        fixture.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
        fixture.run(90);
        const auto contacts = fixture.contactsWith(character, wall);
        REQUIRE_FALSE(contacts.empty());
        for (const auto& contact : contacts)
        {
            CHECK(math::length(contact.normal + math::world::right<float>) < 1.0e-3f);
            CHECK(contact.point.x == doctest::Approx(2.0f).epsilon(0.01));
        }
        CHECK_FALSE(fixture.contactsWith(character, floor).empty());
        CHECK(fixture.ground(character).entity == floor);

        fixture.controller(character).desiredVelocity = { -2.0f, 0.0f, 0.0f };
        fixture.run(10);
        CHECK(fixture.contactsWith(character, wall).empty());
        CHECK_FALSE(fixture.contactsWith(character, floor).empty());
    }

    TEST_CASE("touches the wall it is pressed against in the air")
    {
        Fixture fixture;
        const auto wall = fixture.addBox({ 3.0f, 0.0f, 0.0f }, { 1.0f, 10.0f, 20.0f }); // Its near face at x = 2
        const auto character = fixture.addCharacter({ 1.5f, 0.0f, 0.0f });
        fixture.controller(character).gravityFactor = 0.0f;
        fixture.controller(character).desiredVelocity = { 2.0f, 3.0f, 0.0f };
        fixture.world.begin();
        fixture.run(20);
        for (int step = 0; step < 60; ++step)
        {
            fixture.run(1);
            const auto contacts = fixture.contactsWith(character, wall);
            REQUIRE_FALSE(contacts.empty());
            CHECK(math::length(contacts[0].normal + math::world::right<float>) < 1.0e-3f);
            const auto ground = fixture.ground(character);
            CHECK(ground.state == GroundState::Unsupported);
            CHECK(ground.entity == wall);
        }
    }

    TEST_CASE("walks through a sensor that is neither a contact nor its ground, also down and up a step")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto block = fixture.addBox({ 0.0f, 0.0f, 0.1f }, { 1.0f, 5.0f, 0.1f }); // A step up at x = -1, down at x = 1
        // Flat, so the shortest way out of it is up, as out of ground
        const auto sensor = fixture.addBox({ 0.0f, 0.0f, 0.15f }, { 2.5f, 5.0f, 0.15f });
        fixture.registry().get<Collider>(sensor).sensor = true;
        const auto character = fixture.addCharacter({ -3.0f, 0.0f, 0.0f });
        fixture.world.begin();
        fixture.run(30);
        fixture.controller(character).desiredVelocity = { 2.0f, 0.0f, 0.0f };
        for (int step = 0; step < 180; ++step)
        {
            fixture.run(1);
            CHECK(fixture.contactsWith(character, sensor).empty());
            const auto ground = fixture.ground(character);
            CHECK((ground.entity == floor || ground.entity == block));
        }
        CHECK(fixture.touches(character, sensor) == 1);
        CHECK(fixture.location(character).x > 2.5f);
    }

    TEST_CASE("stands on another character, which is its ground but no contact")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto below = fixture.addCharacter(math::Float3{ 0.0f });
        const auto above = fixture.addCharacter({ 0.0f, 0.0f, 1.9f });
        fixture.world.begin();
        fixture.run(30);

        REQUIRE(fixture.location(above).z > 1.7f);
        CHECK(fixture.ground(above).entity == below);
        CHECK(physics::characterContacts(Entity{ fixture.registry(), above }).empty());
        CHECK(fixture.ground(below).entity == floor);
        CHECK(fixture.contactsWith(below, above).empty());
        CHECK(fixture.touches(above, below) == 1);
    }

    TEST_CASE("falls through a sensor after a save game restored in it, on no ground")
    {
        Fixture original;
        const auto sensor = original.addBox(math::Float3{ 0.0f }, { 5.0f, 5.0f, 0.5f });
        original.registry().get<Collider>(sensor).sensor = true;
        const auto character = original.addCharacter({ 0.0f, 0.0f, 0.6f });
        original.world.begin();
        original.run(20);
        REQUIRE(original.location(character).z > 0.0f);
        REQUIRE(original.location(character).z < 0.5f);

        Fixture restored;
        saveAndRestore(original.world, restored.world);
        const auto copy = restored.registry().find(original.registry().get<StableId>(character));
        REQUIRE(copy);
        restored.controller(copy).physicsState.clear(); // So it looks for its ground anew
        restored.world.begin();
        CHECK(restored.ground(copy).state == GroundState::InAir);
        CHECK_FALSE(restored.ground(copy).entity);
    }

    TEST_CASE("knows its ground at once after a save game, and its contacts after a step")
    {
        Fixture original;
        original.addFloor();
        const auto platform = original.addBox({ 0.0f, 0.0f, 0.5f }, { 2.0f, 2.0f, 0.5f }, RigidBody{ .motionType = physics::MotionType::Kinematic });
        const auto character = original.addCharacter({ 0.0f, 0.0f, 1.0f });
        original.world.begin();
        original.run(30);
        const auto saved = original.ground(character);
        REQUIRE(saved.entity == platform);

        for (const bool withState : { true, false })
        {
            CAPTURE(withState);
            Fixture restored;
            saveAndRestore(original.world, restored.world);
            const auto copy = restored.registry().find(original.registry().get<StableId>(character));
            const auto platformCopy = restored.registry().find(original.registry().get<StableId>(platform));
            REQUIRE(copy);
            if (!withState)
                restored.controller(copy).physicsState.clear();
            restored.world.begin();
            const auto ground = restored.ground(copy);
            CHECK(ground.state == GroundState::OnGround);
            CHECK(math::length(ground.normal - saved.normal) < 1.0e-3f);
            CHECK(ground.entity == platformCopy);
            CHECK(physics::characterContacts(Entity{ restored.registry(), copy }).empty());

            restored.run(1);
            CHECK(restored.contactsWith(copy, platformCopy).size() == 1);
        }
    }

    TEST_CASE("has a ground and contacts only while its character exists")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        const auto has = [&](world::Entity entity) {
            const bool ground = physics::characterGround(Entity{ fixture.registry(), entity }).has_value();
            const bool contacts = !physics::characterContacts(Entity{ fixture.registry(), entity }).empty();
            CHECK(ground == contacts);
            return ground;
        };
        CHECK_FALSE(has(character)); // Before the world begins
        fixture.world.begin();
        fixture.run(30);
        CHECK(has(character));
        CHECK_FALSE(has(floor));
        CHECK_FALSE(has(world::Entity{}));

        fixture.registry().remove<CharacterController>(character);
        CHECK_FALSE(has(character));

        world::World without; // Without a PhysicsSystem
        const auto entity = without.registry().create("Character");
        CHECK_FALSE(physics::characterGround(Entity{ without.registry(), entity }).has_value());
        CHECK(physics::characterContacts(Entity{ without.registry(), entity }).empty());
    }

    TEST_CASE("teleported into the air, it is there at once and falls from there")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(30);
        REQUIRE(fixture.ground(character).entity == floor);
        REQUIRE_FALSE(fixture.contactsWith(character, floor).empty());

        const math::Float3 destination{ 2.0f, 1.0f, 10.0f };
        const auto turn = math::Quat::fromAxisAngle(math::world::up<float>, 1.0f);
        const auto rotation = [&] { return fixture.registry().get<Transform>(character).rotation; };
        // Its ground is the new place's at once, so a jump asked for doesn't push off the floor it left
        fixture.controller(character).desiredVelocity = { 0.0f, 0.0f, 5.0f };
        REQUIRE(physics::teleport(Entity{ fixture.registry(), character }, destination, turn));
        CHECK(fixture.location(character) == destination);
        CHECK(rotation() == turn);
        CHECK(fixture.ground(character).state == GroundState::InAir);
        CHECK_FALSE(fixture.ground(character).entity);
        CHECK(physics::characterContacts(Entity{ fixture.registry(), character }).empty());
        const auto feet = physics::overlapSphere(fixture.registry(), destination + 0.5f * math::world::up<float>, 0.1f);
        CHECK(feet == std::vector{ Entity{ fixture.registry(), character } }); // Its inner body is there too

        // No frame between the two places, halfway through a step or after it
        fixture.world.update(0.5f * STEP);
        CHECK(fixture.location(character) == destination);
        fixture.world.update(0.5f * STEP);
        CHECK(fixture.location(character) == destination);
        CHECK(fixture.velocity(character).z == doctest::Approx(-9.81f * STEP).epsilon(0.01));
        CHECK(rotation() == turn);

        fixture.run(30);
        CHECK(fixture.location(character).z < 9.0f);
        CHECK(fixture.location(character).z > 8.0f);
        // It left the floor once
        CHECK(fixture.ends.size() == 1);
    }

    TEST_CASE("teleported onto a platform while it falls, it stands there and keeps its velocity until then")
    {
        Fixture fixture;
        const auto platform = fixture.addBox({ 10.0f, 0.0f, 4.5f }, { 2.0f, 2.0f, 0.5f });
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 30.0f });
        fixture.world.begin();
        fixture.run(30);
        const auto falling = fixture.velocity(character);
        REQUIRE(falling.z < -4.0f);

        REQUIRE(physics::teleport(Entity{ fixture.registry(), character }, { 10.0f, 0.0f, 5.0f }));
        CHECK(fixture.velocity(character) == falling);
        CHECK(fixture.ground(character).entity == platform);
        CHECK(fixture.controller(character).grounded);
        CHECK(physics::characterContacts(Entity{ fixture.registry(), character }).empty());

        fixture.run(2);
        CHECK(fixture.controller(character).grounded);
        CHECK(math::length(fixture.velocity(character)) < 0.05f);
        CHECK(math::length(fixture.location(character) - math::Float3{ 10.0f, 0.0f, 5.0f }) < 0.05f);
        CHECK_FALSE(fixture.contactsWith(character, platform).empty());
    }

    TEST_CASE("teleported in the step it lands, it falls from a standstill, not at the speed it landed with")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 5.0f });
        fixture.world.begin();
        int frames = 0;
        while (!fixture.controller(character).grounded && ++frames < 120)
            fixture.run(1);
        REQUIRE(fixture.controller(character).grounded);
        REQUIRE(std::abs(fixture.velocity(character).z) < 0.05f);

        REQUIRE(physics::teleport(Entity{ fixture.registry(), character }, { 0.0f, 0.0f, 10.0f }));
        fixture.run(1);
        CHECK(fixture.velocity(character).z > -0.5f);
    }

    TEST_CASE("teleported from a slope it walks up onto a floor, it walks on without a hop")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto ramp = fixture.addBox({ 0.0f, 0.0f, 10.0f }, { 10.0f, 10.0f, 0.5f });
        fixture.registry().get<Transform>(ramp).rotation = math::Quat::fromAxisAngle(math::world::right<float>, 0.5f);
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 10.7f });
        fixture.world.begin();
        fixture.controller(character).desiredVelocity = { 0.0f, 3.0f, 0.0f };
        fixture.run(60);
        REQUIRE(fixture.controller(character).grounded);
        REQUIRE(fixture.velocity(character).z > 1.0f);

        REQUIRE(physics::teleport(Entity{ fixture.registry(), character }, math::Float3{ 0.0f }));
        CHECK(fixture.velocity(character).y == doctest::Approx(3.0f).epsilon(0.02));
        CHECK(fixture.velocity(character).z < 0.1f);
        for (int step = 0; step < 10; ++step)
        {
            fixture.run(1);
            CHECK(fixture.controller(character).grounded);
        }
    }

    TEST_CASE("respawns standing still once its velocity is zeroed")
    {
        Fixture fixture;
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 30.0f });
        fixture.world.begin();
        fixture.run(60);
        REQUIRE(fixture.velocity(character).z < -9.0f);

        REQUIRE(physics::teleport(Entity{ fixture.registry(), character }, { 0.0f, 0.0f, 30.0f }));
        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), character }, math::Float3{ 0.0f }));
        fixture.run(1);
        CHECK(fixture.velocity(character).z == doctest::Approx(-9.81f * STEP).epsilon(0.01));
    }

    TEST_CASE("teleports a child entity's character to a place in the world, also before the character is made")
    {
        Fixture fixture;
        const auto parent = fixture.registry().create("Parent", { 10.0f, 0.0f, 0.0f }, math::Quat::fromAxisAngle(math::world::up<float>, std::numbers::pi_v<float> / 2.0f));
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 3.0f });
        REQUIRE(fixture.registry().setParent(character, parent).has_value());
        CHECK_FALSE(physics::teleport(Entity{ fixture.registry(), character }, math::Float3{ 0.0f }));
        CHECK(fixture.location(character) == math::Float3{ 0.0f, 0.0f, 3.0f });
        fixture.world.begin();
        fixture.controller(character).gravityFactor = 0.0f;
        fixture.run(2);

        // The parent's local X points along the world's Y, its local Y along the world's -X
        const math::Float3 destination{ 7.0f, 2.0f, 5.0f };
        REQUIRE(physics::teleport(Entity{ fixture.registry(), character }, destination));
        CHECK(math::length(fixture.location(character) - math::Float3{ 2.0f, 3.0f, 5.0f }) < 1.0e-4f);
        fixture.run(2);
        CHECK(math::length(fixture.registry().get<GlobalTransform>(character).location() - destination) < 1.0e-4f);

        // One that comes while the world plays is made there at the next fixed step
        fixture.registry().destroy(character);
        const auto late = fixture.addCharacter({ 0.0f, 0.0f, 3.0f });
        fixture.controller(late).gravityFactor = 0.0f;
        REQUIRE(fixture.registry().setParent(late, parent).has_value());
        REQUIRE(physics::teleport(Entity{ fixture.registry(), late }, destination));
        CHECK(math::length(fixture.location(late) - math::Float3{ 2.0f, 3.0f, 5.0f }) < 1.0e-4f);
        fixture.run(2);
        CHECK(math::length(fixture.registry().get<GlobalTransform>(late).location() - destination) < 1.0e-4f);
    }

    TEST_CASE("crouches under a beam, can't stand up there, also after a save game, and can once it walked out")
    {
        Fixture fixture;
        fixture.addFloor();
        fixture.addBox({ 0.0f, 3.0f, 1.7f }, { 2.0f, 1.0f, 0.5f }); // A beam from y = 2 to 4 whose underside is at z = 1.2
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(30);

        const auto size = [](Fixture& world, world::Entity entity) { return std::pair{ world.controller(entity).radius, world.controller(entity).height }; };
        REQUIRE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 0.9f));
        CHECK(size(fixture, character) == std::pair{ 0.3f, 0.9f });
        fixture.controller(character).desiredVelocity = { 0.0f, 3.0f, 0.0f };
        fixture.run(60);
        REQUIRE(fixture.location(character).y == doctest::Approx(3.0f).epsilon(0.05)); // The beam didn't stop it
        CHECK_FALSE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 1.8f));
        CHECK(size(fixture, character) == std::pair{ 0.3f, 0.9f });
        CHECK(fixture.controller(character).grounded);

        Fixture restored;
        saveAndRestore(fixture.world, restored.world);
        restored.world.begin();
        const auto same = restored.registry().find(fixture.registry().get<StableId>(character));
        CHECK(size(restored, same) == std::pair{ 0.3f, 0.9f });
        CHECK_FALSE(physics::resizeCharacter(Entity{ restored.registry(), same }, 0.3f, 1.8f));

        fixture.controller(character).desiredVelocity = { 0.0f, 3.0f, 0.0f };
        fixture.run(40);
        REQUIRE(fixture.location(character).y > 4.5f);
        CHECK(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 1.8f));
        CHECK(size(fixture, character) == std::pair{ 0.3f, 1.8f });
    }

    TEST_CASE("resized, it keeps its feet, its ground and its walk, and a ray meets its new height at once")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto character = fixture.addCharacter({ 1.0f, 0.0f, 0.0f });
        fixture.world.begin();
        fixture.controller(character).desiredVelocity = { 0.0f, 2.0f, 0.0f };
        fixture.run(30);
        const auto top = [&] {
            const auto feet = fixture.location(character);
            const auto hit = physics::raycast(fixture.registry(), { feet.x, feet.y, 5.0f }, -math::world::up<float>, { .maxDistance = 10.0f });
            REQUIRE(hit.has_value());
            CHECK(hit->entity == character);
            return 5.0f - hit->distance;
        };
        // The Transform trails the capsule by a step of the walk, which the top's curve lowers by a millimeter
        CHECK(top() == doctest::Approx(1.8f).epsilon(0.02));

        for (const float height : { 0.9f, 1.8f })
        {
            CAPTURE(height);
            const auto feet = fixture.location(character);
            const auto velocity = fixture.velocity(character);
            REQUIRE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, height));
            CHECK(top() == doctest::Approx(height).epsilon(0.03));
            CHECK(fixture.location(character) == feet);
            CHECK(fixture.velocity(character) == velocity);
            CHECK(fixture.ground(character).state == GroundState::OnGround);
            CHECK(fixture.ground(character).entity == floor);
            fixture.run(1);
            CHECK(math::length(fixture.location(character) - feet - 2.0f * STEP * math::world::forward<float>) < 1.0e-3f);
        }
    }

    TEST_CASE("stands up under a ceiling about 4 cm above its height, not under a lower one")
    {
        for (const auto& [ceiling, fits] : { std::pair{ 1.82f, false }, { 1.86f, true } })
        {
            CAPTURE(ceiling);
            Fixture fixture;
            fixture.addFloor();
            fixture.addBox({ 0.0f, 0.0f, ceiling + 0.5f }, { 2.0f, 2.0f, 0.5f });
            const auto character = fixture.addCharacter(math::Float3{ 0.0f });
            fixture.controller(character).height = 0.9f;
            fixture.world.begin();
            fixture.run(30);
            CHECK(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 1.8f) == fits);
        }
    }

    TEST_CASE("made thinner over an edge, it knows at once that it stands on nothing, and falls")
    {
        Fixture fixture;
        fixture.addBox({ 0.0f, 0.0f, 4.5f }, { 2.0f, 2.0f, 0.5f }); // A platform whose edge is at x = 2
        const auto character = fixture.addCharacter({ 2.1f, 0.0f, 5.0f });
        fixture.world.begin();
        fixture.run(30);
        REQUIRE(fixture.ground(character).state == GroundState::OnGround);

        REQUIRE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.08f, 1.8f));
        CHECK(fixture.ground(character).state == GroundState::InAir);
        fixture.run(30);
        CHECK(fixture.location(character).z < 4.5f);
    }

    TEST_CASE("has its own size whatever sinks into it or is written into its controller, but no other size then")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto block = fixture.addBox({ 5.0f, 0.0f, 1.0f }, math::Float3{ 0.5f }, RigidBody{ .motionType = physics::MotionType::Kinematic });
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.world.begin();
        fixture.run(5);
        REQUIRE(physics::teleport(Entity{ fixture.registry(), block }, { 0.7f, 0.0f, 1.0f })); // 10 cm into the character's side
        fixture.controller(character).height = 5.0f;
        CHECK_FALSE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 1.7f));
        CHECK(fixture.controller(character).height == 5.0f);
        CHECK(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 1.8f));
        CHECK(fixture.controller(character).height == 1.8f);
    }

    TEST_CASE("fits a size about its own wherever it stands and walks")
    {
        Fixture fixture;
        fixture.addFloor();
        fixture.addBox({ 3.0f, 0.0f, 2.0f }, { 1.0f, 10.0f, 2.0f }); // A wall whose near face is at x = 2
        const auto ramp = fixture.addBox({ -10.0f, 0.0f, 10.0f }, { 5.0f, 10.0f, 0.5f });
        fixture.registry().get<Transform>(ramp).rotation = math::Quat::fromAxisAngle(math::world::right<float>, 0.5f);
        const auto standing = fixture.addCharacter({ 0.0f, -5.0f, 0.0f });
        const auto atWall = fixture.addCharacter({ 1.0f, 0.0f, 0.0f });
        const auto onRamp = fixture.addCharacter({ -10.0f, 0.0f, 10.7f });
        fixture.world.begin();
        fixture.controller(atWall).desiredVelocity = { 3.0f, 1.0f, 0.0f };
        fixture.controller(onRamp).desiredVelocity = { 0.0f, 1.0f, 0.0f };
        for (int step = 0; step < 120; ++step)
        {
            fixture.run(1);
            for (const auto character : { standing, atWall, onRamp })
            {
                CAPTURE(step);
                CAPTURE(character == standing);
                CAPTURE(character == atWall);
                // Not its own size, which always fits
                CHECK(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, step % 2 == 0 ? 1.79f : 1.8f));
            }
        }
        CHECK(fixture.controller(onRamp).grounded);
    }

    TEST_CASE("stands up in a sensor, but not into the box on its head, which falls when it crouches")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto sensor = fixture.addBox({ 0.0f, 0.0f, 1.5f }, { 1.0f, 1.0f, 0.4f });
        fixture.registry().get<Collider>(sensor).sensor = true;
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        const auto box = fixture.addBox({ 0.0f, 0.0f, 2.1f }, math::Float3{ 0.25f }, RigidBody{});
        fixture.world.begin();
        fixture.run(300); // Resting long enough to sleep
        REQUIRE(fixture.location(box).z == doctest::Approx(1.8f + 0.25f).epsilon(0.02));

        CHECK_FALSE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 2.0f));
        REQUIRE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 0.9f));
        fixture.run(60);
        CHECK(fixture.location(box).z == doctest::Approx(0.9f + 0.25f).epsilon(0.03));
        CHECK_FALSE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 1.8f));

        fixture.registry().destroyKeepingChildren(box);
        CHECK(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 1.8f));

        // Nor is the sensor its ground, once it floats in it
        fixture.controller(character).gravityFactor = 0.0f;
        REQUIRE(physics::teleport(Entity{ fixture.registry(), character }, { 0.0f, 0.0f, 1.0f }));
        REQUIRE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 0.3f, 0.9f));
        CHECK(fixture.ground(character).state == GroundState::InAir);
        CHECK_FALSE(fixture.ground(character).entity);
    }

    TEST_CASE("grown wider in the air, it stands on the slope it lands on, on the higher part of its rounder bottom")
    {
        Fixture fixture;
        const auto ramp = fixture.addBox({ 0.0f, 0.0f, 0.0f }, { 10.0f, 10.0f, 0.5f });
        fixture.registry().get<Transform>(ramp).rotation = math::Quat::fromAxisAngle(math::world::right<float>, math::radians(45.0f));
        const auto character = fixture.addCharacter({ 0.0f, 0.0f, 4.0f });
        fixture.controller(character).radius = 0.1f;
        fixture.controller(character).height = 2.5f;
        fixture.world.begin();
        fixture.run(1);
        REQUIRE(physics::resizeCharacter(Entity{ fixture.registry(), character }, 1.0f, 2.5f));
        fixture.run(120);
        CHECK(fixture.ground(character).state == GroundState::OnGround);
        CHECK(fixture.ground(character).entity == ramp);
    }

    TEST_CASE("resizes only a character that is made, to a size that makes a capsule")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        const auto resize = [&](world::Entity entity, float radius, float height) { return physics::resizeCharacter(Entity{ fixture.registry(), entity }, radius, height); };
        CHECK_FALSE(resize(character, 0.3f, 0.9f)); // Before the world begins
        CHECK(fixture.controller(character).height == 1.8f);
        fixture.world.begin();
        fixture.run(5);

        constexpr float NOT_A_NUMBER{ std::numeric_limits<float>::quiet_NaN() };
        for (const auto& [radius, height] : { std::pair{ 0.0f, 1.8f }, { -0.3f, 1.8f }, { 0.5f, 1.0f }, { 0.5f, 0.9f }, { NOT_A_NUMBER, 1.8f }, { 0.3f, NOT_A_NUMBER } })
        {
            CAPTURE(radius);
            CAPTURE(height);
            CHECK_FALSE(resize(character, radius, height));
        }
        CHECK(fixture.controller(character).radius == 0.3f);
        CHECK(fixture.controller(character).height == 1.8f);
        CHECK_FALSE(resize(floor, 0.3f, 0.9f));
        CHECK_FALSE(resize(world::Entity{}, 0.3f, 0.9f));

        // One that comes while the world plays is made at the next fixed step, at the size its fields have by then
        const auto late = fixture.addCharacter({ 5.0f, 0.0f, 0.0f });
        CHECK_FALSE(resize(late, 0.3f, 0.9f));
        fixture.run(1);
        CHECK(resize(late, 0.3f, 0.9f));
        fixture.registry().remove<CharacterController>(late);
        CHECK_FALSE(resize(late, 0.3f, 1.8f));

        world::World without; // Without a PhysicsSystem
        const auto entity = without.registry().create("Character");
        without.registry().add<CharacterController>(entity);
        CHECK_FALSE(physics::resizeCharacter(Entity{ without.registry(), entity }, 0.3f, 0.9f));
    }

    TEST_CASE("is no character with a height not above twice its radius")
    {
        Fixture fixture;
        const auto character = fixture.addCharacter(math::Float3{ 0.0f });
        fixture.controller(character) = CharacterController{ .radius = 0.5f, .height = 1.0f };
        fixture.world.begin();
        CHECK_FALSE(fixture.system().hasCharacter(character));
    }
}
