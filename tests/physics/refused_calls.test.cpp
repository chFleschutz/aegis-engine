#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.math;
import aegis.physics;
import aegis.world;
import test_support;

namespace
{
using namespace aegis;
using physics::CharacterController;
using physics::Collider;
using physics::MotionType;
using physics::RigidBody;
using test_support::LogCapture;

constexpr float STEP{ world::FixedStep::DEFAULT_STEP_SEC };
constexpr math::Float3 VECTOR{ 1.0f, 2.0f, 3.0f };

// A call that does something to an entity, by what its warning says can't be done
struct Call
{
    std::string_view name;
    bool (*ask)(Entity);
};

constexpr std::array PUSHES{
    Call{ "set the angular velocity", [](Entity entity) { return physics::setAngularVelocity(entity, VECTOR); } },
    Call{ "add a force", [](Entity entity) { return physics::addForce(entity, VECTOR); } },
    Call{ "add a torque", [](Entity entity) { return physics::addTorque(entity, VECTOR); } },
    Call{ "add an impulse", [](Entity entity) { return physics::addImpulse(entity, VECTOR); } },
    Call{ "add an impulse at a point", [](Entity entity) { return physics::addImpulseAt(entity, VECTOR, VECTOR); } },
};
constexpr Call SET_VELOCITY{ "set the linear velocity", [](Entity entity) { return physics::setLinearVelocity(entity, VECTOR); } };
constexpr Call TELEPORT{ "teleport", [](Entity entity) { return physics::teleport(entity, VECTOR); } };
constexpr Call RESIZE{ "resize the character", [](Entity entity) { return physics::resizeCharacter(entity, 0.3f, 0.9f); } };

auto allCalls() -> std::vector<Call>
{
    std::vector<Call> calls{ std::from_range, PUSHES };
    calls.append_range(std::array{ SET_VELOCITY, TELEPORT, RESIZE });
    return calls;
}

// Ten calls in a row are refused, and log the one line: the call, the reason and 'whom'.
void checkRefused(const Call& call, Entity entity, std::string_view reason, std::string_view whom)
{
    CAPTURE(call.name);
    CAPTURE(reason);
    const LogCapture log;
    for (int i = 0; i < 10; ++i)
        CHECK_FALSE(call.ask(entity));
    CHECK(log.warnings == std::vector{ std::format("Cannot {}: {}{}", call.name, reason, whom) });
}

// A playing world with physics. The caller begins it.
struct Fixture
{
    world::World world;

    Fixture() { world.addSystem<physics::PhysicsSystem>(); }

    auto add(std::string_view name) -> Entity { return Entity{ world.registry(), world.registry().create(std::string{ name }) }; }

    auto addBody(std::string_view name, MotionType motionType) -> Entity
    {
        const auto entity = add(name);
        entity.add<Collider>();
        entity.add<RigidBody>(RigidBody{ .motionType = motionType });
        return entity;
    }

    auto addCharacter(std::string_view name, CharacterController controller = {}) -> Entity
    {
        const auto entity = add(name);
        entity.add<CharacterController>(std::move(controller));
        return entity;
    }

    void step() { world.update(STEP); }
};
}

TEST_SUITE("physics refused calls")
{
    TEST_CASE("an entity without a body, one that is gone and a null one")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto bare = fixture.add("Bare");
        const auto gone = fixture.addBody("Gone", MotionType::Dynamic);
        fixture.world.registry().destroy(gone);
        for (const auto& call : allCalls())
        {
            const bool resizes = call.name == RESIZE.name;
            checkRefused(call, bare, resizes ? "it has no CharacterController" : "it has neither a Collider nor a CharacterController", " (entity 'Bare')");
            checkRefused(call, gone, "the entity is null or gone", " (an entity that is gone)");
            checkRefused(call, Entity{ fixture.world.registry(), {} }, "the entity is null or gone", "");
            CHECK_FALSE(call.ask(Entity{})); // Of no world
        }
    }

    TEST_CASE("a static and a kinematic body, made or still to be made")
    {
        Fixture fixture;
        fixture.world.begin();
        bool made = false;
        SUBCASE("made")
        {
            made = true;
        }
        SUBCASE("still to be made") {}
        const auto wall = fixture.add("Wall");
        wall.add<Collider>();
        const auto rock = fixture.addBody("Rock", MotionType::Static);
        const auto platform = fixture.addBody("Platform", MotionType::Kinematic);
        if (made)
            fixture.step();

        std::vector<Call> calls{ std::from_range, PUSHES };
        calls.push_back(SET_VELOCITY);
        for (const auto& call : calls)
            checkRefused(call, platform, "its body is kinematic, and only a dynamic one takes forces and velocities", " (entity 'Platform')");
        calls.push_back(TELEPORT);
        for (const auto& call : calls)
        {
            checkRefused(call, wall, "its body is static, as it has no RigidBody", " (entity 'Wall')");
            checkRefused(call, rock, "its body is static", " (entity 'Rock')");
        }
    }

    TEST_CASE("a character, made or still to be made")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto character = fixture.addCharacter("Hero");
        checkRefused(RESIZE, character, "the next fixed step makes its character, at the size its CharacterController holds then", " (entity 'Hero')");
        checkRefused(PUSHES[0], character, "it is a character, which takes only a linear velocity", " (entity 'Hero')");
        fixture.step();
        checkRefused(PUSHES[1], character, "it is a character, which takes only a linear velocity", " (entity 'Hero')");

        const Call flat{ RESIZE.name, [](Entity entity) { return physics::resizeCharacter(entity, 0.5f, 0.9f); } };
        checkRefused(flat, character, "a capsule needs a radius above zero and a height above twice its radius", " (entity 'Hero')");
    }

    TEST_CASE("a body whose collision mesh is loading, and one the step could not make")
    {
        Fixture fixture;
        AssetCache cache;
        fixture.world.begin();
        const auto rock = fixture.add("Rock");
        rock.add<Collider>(Collider{ .shape = physics::ConvexShape{ .mesh = cache.reserve<assets::CollisionMesh>(assets::AssetId{ 0x4d48 }) } });
        rock.add<RigidBody>();
        const auto broken = fixture.add("Broken");
        broken.add<Collider>(Collider{ .shape = physics::ConvexShape{} });
        broken.add<RigidBody>();
        const auto flat = fixture.addCharacter("Flat", CharacterController{ .radius = 0.5f, .height = 0.5f });
        {
            const LogCapture log; // The step's own warnings about the last two
            fixture.step();
            CHECK(log.warnings.size() == 2);
        }
        checkRefused(SET_VELOCITY, rock, "its collision mesh is still loading", " (entity 'Rock')");
        checkRefused(TELEPORT, broken, "its body could not be made, as an earlier warning says", " (entity 'Broken')");
        checkRefused(RESIZE, flat, "its character could not be made, as an earlier warning says", " (entity 'Flat')");
    }

    TEST_CASE("before the physics begins")
    {
        Fixture fixture;
        const auto ball = fixture.addBody("Ball", MotionType::Dynamic);
        for (const auto& call : allCalls())
            checkRefused(call, ball, "the physics has not begun yet, as in the onCreate of a scene's start", " (entity 'Ball')");
    }

    TEST_CASE("a world without a PhysicsSystem warns once, whatever is asked of it")
    {
        world::World world;
        const auto ball = Entity{ world.registry(), world.registry().create("Ball") };
        ball.add<Collider>();
        ball.add<RigidBody>();
        world.begin();
        const LogCapture log;
        for (int i = 0; i < 10; ++i)
        {
            for (const auto& call : allCalls())
                CHECK_FALSE(call.ask(ball));
            CHECK_FALSE(physics::setGravity(world.registry(), VECTOR));
        }
        CHECK(log.warnings == std::vector<std::string>{ "Nothing moves by physics in this world: it has no PhysicsSystem" });
    }

    TEST_CASE("log nothing when it is no failure")
    {
        Fixture fixture;
        fixture.world.begin();
        const auto platform = fixture.add("Block"); // 1 m above the character's feet: it stands up into it
        platform.get<Transform>().location = { 0.0f, 0.0f, 1.5f };
        platform.add<Collider>();
        const auto character = fixture.addCharacter("Hero", CharacterController{ .radius = 0.3f, .height = 0.9f, .gravityFactor = 0.0f });
        const auto ball = fixture.addBody("Ball", MotionType::Dynamic);
        ball.get<Transform>().location = { 5.0f, 0.0f, 0.0f };
        const auto bare = fixture.add("Bare");
        const LogCapture log;

        // Kept for the bodies and the character the next step makes
        for (const auto& call : PUSHES)
            CHECK(call.ask(ball));
        CHECK(SET_VELOCITY.ask(ball));
        CHECK(physics::teleport(ball, { 5.0f, 0.0f, 0.0f }));
        CHECK(physics::setLinearVelocity(character, math::Float3{ 0.0f }));
        fixture.step();
        CHECK_FALSE(physics::resizeCharacter(character, 0.3f, 1.8f)); // It doesn't fit under the block

        // The questions
        for (const auto entity : { bare, Entity{ fixture.world.registry(), {} }, Entity{} })
        {
            CHECK_FALSE(physics::linearVelocity(entity));
            CHECK_FALSE(physics::angularVelocity(entity));
        }
        CHECK(log.warnings.empty());
    }
}
