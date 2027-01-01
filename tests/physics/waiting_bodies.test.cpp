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
using physics::SphereShape;
using test_support::LogCapture;

constexpr auto FRAME_RATES = std::to_array({ 30.0f, 60.0f, 144.0f, 240.0f });
constexpr float STEP{ world::FixedStep::DEFAULT_STEP_SEC };

constexpr math::Float3 START{ 1.0f, 2.0f, 30.0f };

// A body that keeps its velocity: no damping, no gravity.
constexpr RigidBody FREE_BODY{ .mass = 2.0f, .linearDamping = 0.0f, .angularDamping = 0.0f, .gravityFactor = 0.0f };

auto near(const math::Float3& a, const math::Float3& b, float tolerance = 1.0e-4f) -> bool
{
    return math::length(a - b) <= tolerance;
}

// A playing world with physics, to which the tests add entities whose bodies the next fixed step makes.
struct Fixture
{
    world::World world;

    Fixture()
    {
        world.addSystem<physics::PhysicsSystem>();
        world.addSystem<world::TransformSystem>();
        world.begin();
    }

    auto registry() -> world::Registry& { return world.registry(); }
    auto system() -> physics::PhysicsSystem& { return *registry().context<physics::PhysicsSystem>(); }

    // An entity with a ball for a Collider: its inertia is 2/5 m r², 0.2 kg m² for FREE_BODY's mass.
    auto addBall(std::optional<RigidBody> body = FREE_BODY) -> world::Entity
    {
        const auto entity = registry().create("Ball", START);
        registry().add<Collider>(entity, Collider{ .shape = SphereShape{ .radius = 0.5f } });
        if (body)
            registry().add<RigidBody>(entity, *body);
        return entity;
    }

    auto addCharacter() -> world::Entity
    {
        const auto entity = registry().create("Character", START);
        registry().add<CharacterController>(entity, CharacterController{ .gravityFactor = 0.0f });
        return entity;
    }

    void replaceBody(world::Entity entity, const RigidBody& body)
    {
        registry().remove<RigidBody>(entity);
        registry().add<RigidBody>(entity, body);
    }

    // Runs frames until the next fixed step ran.
    void runToStep(float frameRate = 60.0f)
    {
        const auto steps = world.time().steps;
        for (int frame = 0; frame < 10 && world.time().steps == steps; ++frame)
            world.update(1.0f / frameRate);
        REQUIRE(world.time().steps > steps);
    }

    auto location(world::Entity entity) -> math::Float3 { return registry().get<Transform>(entity).location; }

    // The live velocities, which a dynamic body has once it is made.
    auto velocity(world::Entity entity) -> math::Float3
    {
        const auto velocity = physics::linearVelocity(Entity{ registry(), entity });
        REQUIRE(velocity.has_value());
        return *velocity;
    }
    auto spin(world::Entity entity) -> math::Float3
    {
        const auto spin = physics::angularVelocity(Entity{ registry(), entity });
        REQUIRE(spin.has_value());
        return *spin;
    }
};

// How many of the setters that act on a dynamic body take the entity.
auto takers(world::Registry& registry, world::Entity entity) -> int
{
    const math::Float3 v{ 1.0f, 2.0f, 3.0f };
    int count = 0;
    count += physics::setLinearVelocity(Entity{ registry, entity }, v);
    count += physics::setAngularVelocity(Entity{ registry, entity }, v);
    count += physics::addForce(Entity{ registry, entity }, v);
    count += physics::addTorque(Entity{ registry, entity }, v);
    count += physics::addImpulse(Entity{ registry, entity }, v);
    count += physics::addImpulseAt(Entity{ registry, entity }, v, v);
    return count;
}
}

TEST_SUITE("physics waiting bodies")
{
    TEST_CASE("a ball teleported in a later frame than its spawn is drawn there before its body is made")
    {
        const math::Float3 elsewhere{ 5.0f, 0.0f, 40.0f };
        Fixture fixture;
        const auto ball = fixture.addBall();
        const auto drawn = [&] { return fixture.registry().get<GlobalTransform>(ball).location(); };
        fixture.world.update(1.0f / 240.0f);
        REQUIRE(fixture.world.time().steps == 0);
        CHECK(near(drawn(), START));

        REQUIRE(physics::teleport(Entity{ fixture.registry(), ball }, elsewhere));
        fixture.world.update(1.0f / 240.0f);
        REQUIRE(fixture.world.time().steps == 0);
        CHECK_FALSE(fixture.system().hasBody(ball));
        CHECK(near(drawn(), elsewhere));
    }

    TEST_CASE("a ball thrown before its body is made flies from its first step, whatever changed last, at any frame rate")
    {
        const math::Float3 elsewhere{ 5.0f, 0.0f, 40.0f };
        const math::Float3 last{ -5.0f, 3.0f, 20.0f };
        struct Case
        {
            std::string_view name;
            std::function<void(Fixture&, world::Entity)> change; // After the throw
            math::Float3 velocity;
            math::Float3 from;
        };
        auto heavy = FREE_BODY;
        heavy.mass = 4.0f;
        const auto cases = std::to_array<Case>({
            { "nothing", [](Fixture&, world::Entity) {}, { 3.0f, 2.0f, 0.0f }, elsewhere },
            { "the mass", [](Fixture& f, world::Entity e) { f.registry().get<RigidBody>(e).mass = 4.0f; }, { 3.0f, 1.0f, 0.0f }, elsewhere },
            { "the RigidBody", [&](Fixture& f, world::Entity e) { f.replaceBody(e, heavy); }, { 3.0f, 1.0f, 0.0f }, elsewhere },
            { "the Transform", [&](Fixture& f, world::Entity e) { f.registry().get<Transform>(e).location = last; }, { 3.0f, 2.0f, 0.0f }, last },
        });
        for (const float frameRate : FRAME_RATES)
        {
            for (const auto& [name, change, velocity, from] : cases)
            {
                CAPTURE(frameRate);
                CAPTURE(name);
                Fixture fixture;
                const auto ball = fixture.addBall();
                REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), ball }, { 3.0f, 0.0f, 0.0f }));
                REQUIRE(physics::addImpulse(Entity{ fixture.registry(), ball }, { 0.0f, 4.0f, 0.0f }));
                REQUIRE(physics::teleport(Entity{ fixture.registry(), ball }, elsewhere));
                CHECK(fixture.location(ball) == elsewhere);
                change(fixture, ball);
                CHECK_FALSE(fixture.system().hasBody(ball));
                CHECK_FALSE(physics::linearVelocity(Entity{ fixture.registry(), ball }).has_value());

                fixture.runToStep(frameRate);
                CHECK(near(fixture.velocity(ball), velocity));
                const auto steps = static_cast<float>(fixture.world.time().steps);
                CHECK(physics::overlapSphere(fixture.registry(), from + velocity * (steps * STEP), 0.01f) == std::vector{ Entity{ fixture.registry(), ball } });

                // It is thrown once
                fixture.runToStep(frameRate);
                CHECK(near(fixture.velocity(ball), velocity));
            }
        }
    }

    TEST_CASE("a velocity set before the body is made replaces its initial velocity, and an impulse adds to it")
    {
        auto body = FREE_BODY;
        body.initialVelocity = { 0.0f, 20.0f, 0.0f };
        Fixture fixture;
        const auto thrown = fixture.addBall(body);
        const auto pushed = fixture.addBall(body);
        fixture.registry().get<Transform>(pushed).location.x += 10.0f;
        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), thrown }, { 3.0f, 0.0f, 0.0f }));
        REQUIRE(physics::addImpulse(Entity{ fixture.registry(), pushed }, { 4.0f, 0.0f, 0.0f }));
        fixture.runToStep();
        CHECK(near(fixture.velocity(thrown), { 3.0f, 0.0f, 0.0f }));
        CHECK(near(fixture.velocity(pushed), { 2.0f, 20.0f, 0.0f })); // 4 Ns on 2 kg
    }

    TEST_CASE("does what was asked in call order once the body is made")
    {
        Fixture fixture;
        const auto set = fixture.addBall();
        REQUIRE(physics::addImpulse(Entity{ fixture.registry(), set }, { 0.0f, 4.0f, 0.0f }));
        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), set }, { 3.0f, 0.0f, 0.0f }));

        // Forces act for the first step only, 2 N on 2 kg and 1 N m on 0.2 kg m²
        const auto pushed = fixture.addBall();
        fixture.registry().get<Transform>(pushed).location.x += 10.0f;
        REQUIRE(physics::addForce(Entity{ fixture.registry(), pushed }, { 1.0f, 0.0f, 0.0f }));
        REQUIRE(physics::addForce(Entity{ fixture.registry(), pushed }, { 1.0f, 0.0f, 0.0f }));
        REQUIRE(physics::addTorque(Entity{ fixture.registry(), pushed }, math::world::up<float>));

        const auto spun = fixture.addBall();
        fixture.registry().get<Transform>(spun).location.x += 20.0f;
        REQUIRE(physics::setAngularVelocity(Entity{ fixture.registry(), spun }, { 0.0f, 0.0f, 2.0f }));

        // At its top, where the step makes it
        const auto hit = fixture.addBall();
        const auto impulse = math::world::right<float> * 0.2f;
        const auto top = math::world::up<float> * 0.5f;
        REQUIRE(physics::addImpulseAt(Entity{ fixture.registry(), hit }, impulse, math::Float3{ 0.0f, 50.0f, 0.0f } + top));
        REQUIRE(physics::teleport(Entity{ fixture.registry(), hit }, { 0.0f, 50.0f, 0.0f }));

        for (int step = 0; step < 3; ++step)
        {
            fixture.runToStep();
            CHECK(near(fixture.velocity(set), { 3.0f, 0.0f, 0.0f }));
            CHECK(near(fixture.velocity(pushed), { STEP, 0.0f, 0.0f }));
            CHECK(near(fixture.spin(pushed), math::world::up<float> * (5.0f * STEP), 1.0e-3f));
            CHECK(near(fixture.spin(spun), { 0.0f, 0.0f, 2.0f }));
            CHECK(near(fixture.velocity(hit), impulse / 2.0f));
            CHECK(near(fixture.spin(hit), math::cross(top, impulse) / 0.2f, 1.0e-3f));
        }
    }

    TEST_CASE("a character is thrown and teleported before it is made, at any frame rate")
    {
        const math::Float3 elsewhere{ 5.0f, 0.0f, 40.0f };
        const auto rise = math::world::up<float> * 4.0f; // The walk takes the part across the up axis
        for (const float frameRate : FRAME_RATES)
        {
            CAPTURE(frameRate);
            Fixture fixture;
            const auto character = fixture.addCharacter();
            REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), character }, rise));
            REQUIRE(physics::teleport(Entity{ fixture.registry(), character }, elsewhere, math::Quat::fromAxisAngle(math::world::up<float>, 1.0f)));
            CHECK(fixture.location(character) == elsewhere);
            CHECK_FALSE(physics::linearVelocity(Entity{ fixture.registry(), character }).has_value());

            fixture.runToStep(frameRate);
            CHECK(near(fixture.velocity(character), rise));
            // One step later the Transform is past where that step started
            const auto steps = static_cast<float>(fixture.world.time().steps);
            fixture.runToStep(frameRate);
            CHECK(near(fixture.velocity(character), rise));
            CHECK(fixture.location(character).z >= elsewhere.z + rise.z * STEP * steps - 1.0e-3f);
            CHECK(fixture.location(character).x == doctest::Approx(elsewhere.x));
            CHECK(math::eulerAngles(fixture.registry().get<Transform>(character).rotation).z == doctest::Approx(1.0f));

            // A Transform written last places it too
            const auto late = fixture.addCharacter();
            REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), late }, rise));
            fixture.registry().get<Transform>(late).location = -elsewhere;
            fixture.runToStep(frameRate);
            CHECK(near(fixture.velocity(late), rise));
            CHECK(near(fixture.location(late), -elsewhere, 0.2f));
        }
    }

    TEST_CASE("a waiting character takes a linear velocity only, also one that was to be a body")
    {
        Fixture fixture;
        const auto character = fixture.addCharacter();
        CHECK(takers(fixture.registry(), character) == 1);

        const auto ball = fixture.addBall();
        fixture.registry().get<Transform>(ball).location.x += 10.0f;
        const auto rise = math::world::up<float> * 4.0f;
        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), ball }, rise));
        REQUIRE(physics::addImpulse(Entity{ fixture.registry(), ball }, rise));
        fixture.registry().add<CharacterController>(ball, CharacterController{ .gravityFactor = 0.0f });
        fixture.registry().remove<Collider>(ball); // Which does nothing on a character
        LogCapture capture;
        fixture.runToStep();
        REQUIRE(fixture.system().hasCharacter(ball));
        CHECK(near(fixture.velocity(ball), rise));
    }

    TEST_CASE("teleports a waiting body or character that has a saved motion, which it keeps")
    {
        const math::Float3 elsewhere{ 5.0f, 0.0f, 40.0f };
        const auto velocity = math::world::up<float> * 3.0f;
        Fixture saved;
        const auto ball = saved.addBall();
        const auto character = saved.addCharacter();
        saved.registry().get<Transform>(character).location.x += 10.0f;
        REQUIRE(physics::setLinearVelocity(Entity{ saved.registry(), ball }, velocity));
        REQUIRE(physics::setLinearVelocity(Entity{ saved.registry(), character }, velocity));
        saved.runToStep();
        saved.system().onSnapshot(saved.registry());

        // As a restored body whose collision mesh loaded only after the world began
        Fixture restored;
        const auto ballCopy = restored.registry().create("Ball", START);
        restored.registry().add<Collider>(ballCopy, saved.registry().get<Collider>(ball));
        restored.registry().add<RigidBody>(ballCopy, saved.registry().get<RigidBody>(ball));
        const auto characterCopy = restored.registry().create("Character", START);
        restored.registry().add<CharacterController>(characterCopy, saved.registry().get<CharacterController>(character));
        const auto beside = elsewhere + math::Float3{ 10.0f, 0.0f, 0.0f };
        REQUIRE(physics::teleport(Entity{ restored.registry(), ballCopy }, elsewhere));
        REQUIRE(physics::teleport(Entity{ restored.registry(), characterCopy }, beside));

        restored.runToStep();
        CHECK(near(restored.velocity(ballCopy), velocity));
        CHECK(near(restored.velocity(characterCopy), velocity));
        CHECK(physics::overlapSphere(restored.registry(), elsewhere + velocity * STEP, 0.01f) == std::vector{ Entity{ restored.registry(), ballCopy } });
        CHECK(near(restored.location(characterCopy), beside, 0.1f));
    }

    TEST_CASE("keeps what was asked through a pause")
    {
        Fixture fixture;
        fixture.world.setTimeScale(0.0f);
        const auto ball = fixture.addBall();
        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), ball }, { 3.0f, 0.0f, 0.0f }));
        for (int frame = 0; frame < 20; ++frame)
            fixture.world.update(STEP);
        CHECK_FALSE(fixture.system().hasBody(ball));

        fixture.world.setTimeScale(1.0f);
        fixture.runToStep();
        CHECK(near(fixture.velocity(ball), { 3.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("throws the dynamic body that takes the place of a static or dynamic one")
    {
        const math::Float3 elsewhere{ 5.0f, 0.0f, 40.0f };
        const math::Float3 velocity{ 3.0f, 0.0f, 0.0f };
        for (const bool dynamic : { false, true })
        {
            CAPTURE(dynamic);
            Fixture fixture;
            const auto ball = fixture.addBall(dynamic ? std::optional{ FREE_BODY } : std::nullopt);
            fixture.runToStep();
            REQUIRE(fixture.system().hasBody(ball));

            if (dynamic)
                fixture.replaceBody(ball, FREE_BODY);
            else
                fixture.registry().add<RigidBody>(ball, FREE_BODY);
            REQUIRE(physics::teleport(Entity{ fixture.registry(), ball }, elsewhere));
            REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), ball }, velocity));
            // The dynamic body is there until the step, and shows the velocity it was given
            CHECK(physics::linearVelocity(Entity{ fixture.registry(), ball }).has_value() == dynamic);
            if (dynamic)
                CHECK(near(fixture.velocity(ball), velocity));

            fixture.runToStep();
            CHECK(near(fixture.velocity(ball), velocity));
            CHECK(physics::overlapSphere(fixture.registry(), elsewhere + velocity * STEP, 0.01f) == std::vector{ Entity{ fixture.registry(), ball } });
        }
    }

    TEST_CASE("refuses a body that will be static, kinematic or none")
    {
        const math::Float3 elsewhere{ 5.0f, 0.0f, 40.0f };
        Fixture fixture;
        const auto wall = fixture.addBall(std::nullopt);
        const auto stationary = fixture.addBall(RigidBody{ .motionType = MotionType::Static });
        const auto shapeless = fixture.registry().create("Shapeless", START);
        fixture.registry().add<RigidBody>(shapeless, FREE_BODY);
        for (const auto entity : { wall, stationary, shapeless })
        {
            CHECK(takers(fixture.registry(), entity) == 0);
            CHECK_FALSE(physics::teleport(Entity{ fixture.registry(), entity }, elsewhere));
            CHECK(fixture.location(entity) == START);
        }

        // teleport moves a kinematic body, the others don't
        const auto platform = fixture.addBall(RigidBody{ .motionType = MotionType::Kinematic });
        CHECK(takers(fixture.registry(), platform) == 0);
        CHECK(physics::teleport(Entity{ fixture.registry(), platform }, elsewhere));
        fixture.runToStep();
        CHECK(physics::overlapSphere(fixture.registry(), elsewhere, 0.01f) == std::vector{ Entity{ fixture.registry(), platform } });

        // A dynamic body that lost its RigidBody becomes a static one
        const auto ball = fixture.addBall();
        fixture.runToStep();
        REQUIRE(takers(fixture.registry(), ball) == 6);
        fixture.registry().remove<RigidBody>(ball);
        CHECK(takers(fixture.registry(), ball) == 0);
    }

    TEST_CASE("refuses a body while its collision mesh loads, and takes it once the mesh is there")
    {
        const math::Float3 elsewhere{ 5.0f, 0.0f, 40.0f };
        Fixture fixture;
        AssetCache cache;
        constexpr assets::AssetId meshId{ 0x4d48 };
        const auto rock = fixture.registry().create("Rock", START);
        fixture.registry().add<Collider>(rock, Collider{ .shape = physics::ConvexShape{ .mesh = cache.reserve<assets::CollisionMesh>(meshId) } });
        fixture.registry().add<RigidBody>(rock, FREE_BODY);
        for (int step = 0; step < 2; ++step)
        {
            CHECK(takers(fixture.registry(), rock) == 0);
            CHECK_FALSE(physics::teleport(Entity{ fixture.registry(), rock }, elsewhere));
            fixture.runToStep();
        }

        const assets::CollisionMesh tetrahedron{ .positions = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } } };
        (void)cache.fill(meshId, std::make_shared<assets::CollisionMesh>(tetrahedron));
        CHECK_FALSE(fixture.system().hasBody(rock));
        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), rock }, { 3.0f, 0.0f, 0.0f }));
        fixture.runToStep();
        CHECK(near(fixture.velocity(rock), { 3.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("what was asked goes with the Collider, the CharacterController or the body the step doesn't make")
    {
        const math::Float3 velocity{ 0.0f, 0.0f, 3.0f };
        Fixture fixture;
        LogCapture capture;
        const auto thrown = [&](world::Entity entity) {
            REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), entity }, velocity));
            return entity;
        };

        // Another Collider makes a body that nobody threw
        const auto reshaped = thrown(fixture.addBall());
        const auto collider = fixture.registry().get<Collider>(reshaped);
        fixture.registry().remove<Collider>(reshaped);
        CHECK(takers(fixture.registry(), reshaped) == 0);
        CHECK(std::exchange(capture.warnings, {}).size() == 6); // Each says so
        fixture.registry().add<Collider>(reshaped, collider);

        const auto recast = thrown(fixture.addCharacter());
        fixture.registry().remove<CharacterController>(recast);
        fixture.registry().add<CharacterController>(recast, CharacterController{ .gravityFactor = 0.0f });

        // A step that makes no body, or a static one, takes it too
        const auto broken = thrown(fixture.addBall());
        std::get<SphereShape>(fixture.registry().get<Collider>(broken).shape).radius = 0.0f;
        const auto stopped = thrown(fixture.addBall());
        fixture.registry().remove<RigidBody>(stopped);

        fixture.registry().destroy(thrown(fixture.addBall()));

        CHECK(capture.warnings.empty());
        fixture.runToStep();
        CHECK(capture.warnings.size() == 1);
        CHECK(capture.count("'Ball' has no body") == 1);
        CHECK(fixture.system().bodyCount() == 2);
        CHECK(near(fixture.velocity(reshaped), math::Float3{ 0.0f }));
        CHECK(near(fixture.velocity(recast), math::Float3{ 0.0f }));

        std::get<SphereShape>(fixture.registry().get<Collider>(broken).shape).radius = 0.5f;
        fixture.replaceBody(broken, FREE_BODY);
        fixture.registry().add<RigidBody>(stopped, FREE_BODY);
        fixture.runToStep();
        CHECK(near(fixture.velocity(broken), math::Float3{ 0.0f }));
        CHECK(near(fixture.velocity(stopped), math::Float3{ 0.0f }));
    }
}
