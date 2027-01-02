#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.math;
import aegis.physics;
import aegis.reflect;
import aegis.serialize;
import aegis.world;
import test_support;

// What scripts asked of a body or character that the next fixed step makes, through a save game made before that step.
namespace
{
using namespace aegis;
using physics::CharacterController;
using physics::Collider;
using physics::RigidBody;
using physics::SphereShape;
using test_support::LogCapture;

constexpr float STEP{ world::FixedStep::DEFAULT_STEP_SEC };
constexpr math::Float3 START{ 1.0f, 2.0f, 30.0f };
constexpr math::Float3 THROW{ 3.0f, 0.0f, 4.0f };

auto near(const math::Float3& a, const math::Float3& b, float tolerance = 1.0e-4f) -> bool
{
    return math::length(a - b) <= tolerance;
}

// A world with physics.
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

    auto addBall(std::optional<RigidBody> body = RigidBody{}) -> Entity
    {
        const auto entity = registry().create("Ball", START);
        registry().add<Collider>(entity, Collider{ .shape = SphereShape{ .radius = 0.5f } });
        if (body)
            registry().add<RigidBody>(entity, *body);
        return Entity{ registry(), entity };
    }

    auto addCharacter() -> Entity
    {
        const auto entity = registry().create("Character", START);
        registry().add<CharacterController>(entity);
        return Entity{ registry(), entity };
    }

    void run(int frames, float seconds = STEP)
    {
        for (int frame = 0; frame < frames; ++frame)
            world.update(seconds);
    }
};

// A ball in flight, whose RigidBody is then replaced: the next step makes it another body, at rest.
auto replacedInFlight(Fixture& f) -> Entity
{
    const auto ball = f.addBall();
    f.world.begin();
    REQUIRE(physics::setLinearVelocity(ball, { 0.0f, 6.0f, 0.0f }));
    REQUIRE(physics::setAngularVelocity(ball, { 0.0f, 5.0f, 0.0f }));
    f.run(5);
    f.registry().remove<RigidBody>(ball);
    f.registry().add<RigidBody>(ball, RigidBody{ .mass = 2.0f });
    return ball;
}

struct Types
{
    reflect::TypeRegistry types;

    Types()
    {
        REQUIRE(world::registerComponents(types).has_value());
        REQUIRE(physics::registerComponents(types).has_value());
    }
};

auto save(world::World& world) -> std::string
{
    const Types registered;
    auto saveGame = serialize::snapshot(world, registered.types);
    REQUIRE(saveGame.has_value());
    return serialize::writeSaveGame(*saveGame).value();
}

// Restores the save game into 'to', which has no entities yet, and returns the copy of 'original' there.
auto restore(const std::string& text, Fixture& to, Entity original) -> Entity
{
    const Types registered;
    auto parsed = serialize::parseSaveGame(text, registered.types);
    REQUIRE(parsed.has_value());
    REQUIRE(serialize::restore(to.world, registered.types, *parsed).has_value());
    const auto copy = to.registry().find(original.get<StableId>());
    REQUIRE(copy);
    return Entity{ to.registry(), copy };
}

// Whether both are at the same place and move alike, now that both have their bodies.
void checkAlike(Entity a, Entity b, float tolerance = 1.0e-4f)
{
    CHECK(near(a.get<Transform>().location, b.get<Transform>().location, tolerance));
    const auto velocityA = physics::linearVelocity(a);
    const auto velocityB = physics::linearVelocity(b);
    REQUIRE(velocityA.has_value());
    REQUIRE(velocityB.has_value());
    CHECK(near(*velocityA, *velocityB));
    const auto spinA = physics::angularVelocity(a); // None for a character
    const auto spinB = physics::angularVelocity(b);
    REQUIRE(spinA.has_value() == spinB.has_value());
    if (spinA)
        CHECK(near(*spinA, *spinB, 1.0e-3f));
}
}

TEST_SUITE("physics saved calls")
{
    TEST_CASE("what was asked just before a save is done in the restored world as in the saved one, which the save changes nothing in")
    {
        struct Case
        {
            std::string_view name;
            std::function<Entity(Fixture&)> make; // Begins the world
            std::function<bool(Entity)> ask;
            float drift{ 0.0f }; // How far the old body still takes the Transform between the save and the step
        };
        const auto begun = [](Fixture& f) -> Fixture& {
            f.world.begin();
            return f;
        };
        const auto thrown = [](Entity e) { return physics::setLinearVelocity(e, THROW); };
        const auto cases = std::to_array<Case>({
            { "a ball", [&](Fixture& f) { return begun(f).addBall(); }, thrown },
            { "a character", [&](Fixture& f) { return begun(f).addCharacter(); }, thrown },
            { "two impulses and a torque", [&](Fixture& f) { return begun(f).addBall(); }, [](Entity e) { return physics::addImpulse(e, THROW) && physics::addImpulse(e, { 0.0f, 1.0f / 3.0f, 0.0f }) && physics::addTorque(e, { 5.0f, 0.0f, 7.0f }); } },
            { "every call, in order", [&](Fixture& f) { return begun(f).addBall(); }, [](Entity e) { return physics::addImpulse(e, THROW) && physics::setLinearVelocity(e, { 0.0f, 2.0f, 0.0f }) && physics::setAngularVelocity(e, { 1.0f, 0.0f, 0.0f }) &&
                                                                                                            physics::addForce(e, { 60.0f, 0.0f, 0.0f }) && physics::addTorque(e, { 0.0f, 5.0f, 0.0f }) && physics::addImpulseAt(e, { 1.0f, 0.0f, 0.0f }, START + math::worldUp * 0.5f); } },
            { "an impulse on top of an initial velocity", [&](Fixture& f) { return begun(f).addBall(RigidBody{ .initialVelocity = { 0.0f, 2.0f, 0.0f } }); }, [](Entity e) { return physics::addImpulse(e, THROW); } },
            { "a body in flight that is replaced", replacedInFlight, [](Entity e) { return physics::addImpulse(e, THROW) && physics::addTorque(e, { 5.0f, 0.0f, 0.0f }); }, 6.0f * STEP },
            { "a body in flight that is replaced, asked nothing", replacedInFlight, [](Entity) { return true; }, 6.0f * STEP },
            { "a static body that turns dynamic", [&](Fixture& f) {
                 const auto ball = begun(f).addBall(std::nullopt);
                 f.run(2);
                 f.registry().add<RigidBody>(ball, RigidBody{ .initialVelocity = { 0.0f, 2.0f, 0.0f } }); // Not used: it replaces a body
                 return ball;
             },
                thrown },
            { "a body whose Collider is replaced", [&](Fixture& f) {
                 const auto ball = begun(f).addBall();
                 f.run(5);
                 f.registry().remove<Collider>(ball);
                 f.registry().add<Collider>(ball, Collider{ .shape = SphereShape{ .radius = 0.25f } });
                 return ball;
             },
                thrown },
        });
        struct Moment
        {
            std::string_view name;
            int frames;    // Between the call and the save
            float seconds; // Each
            bool paused;
        };
        const auto moments = std::to_array<Moment>({
            { "in the same frame", 0, STEP, false },
            { "in a later frame", 2, STEP / 4.0f, false },
            { "while time stands still", 3, STEP, true },
        });

        for (const auto& moment : moments)
        {
            for (const auto& [name, make, ask, drift] : cases)
            {
                CAPTURE(moment.name);
                CAPTURE(name);
                const auto prepare = [&](Fixture& fixture) {
                    const auto entity = make(fixture);
                    fixture.world.setTimeScale(moment.paused ? 0.0f : 1.0f);
                    REQUIRE(ask(entity));
                    const auto steps = fixture.world.time().steps;
                    fixture.run(moment.frames, moment.seconds);
                    REQUIRE(fixture.world.time().steps == steps);
                    return entity;
                };
                Fixture untouched;
                const auto expected = prepare(untouched);
                Fixture saved;
                const auto entity = prepare(saved);
                Fixture restored;
                const auto copy = restore(save(saved.world), restored, entity);
                restored.world.begin();

                const auto steps = saved.world.time().steps;
                for (int frame = 0; frame < 24; ++frame)
                {
                    for (auto* fixture : { &untouched, &saved, &restored })
                    {
                        if (frame == 4)
                            fixture->world.setTimeScale(1.0f);
                        fixture->world.update(moment.seconds);
                    }
                    REQUIRE(restored.world.time().steps == saved.world.time().steps);
                    if (saved.world.time().steps == steps)
                        continue; // Its body is not made yet
                    checkAlike(entity, expected);
                    checkAlike(copy, entity, moment.frames != 0 && !moment.paused ? drift + 1.0e-4f : 1.0e-4f);
                }
                REQUIRE(saved.world.time().steps > steps + 2);
            }
        }
    }

    TEST_CASE("what was asked before a save waits in the restored world for a collision mesh that loads late, also through another save")
    {
        constexpr assets::AssetId meshId{ 0x4d48 };
        const auto tetrahedron = std::make_shared<assets::CollisionMesh>(assets::CollisionMesh{
            .positions = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } } });
        Fixture original;
        original.world.begin();
        const auto rock = original.registry().create("Rock", START);
        original.registry().add<Collider>(rock, Collider{ .shape = physics::ConvexShape{ .mesh = assets::AssetRef<assets::CollisionMesh>::ready(meshId, tetrahedron) } });
        original.registry().add<RigidBody>(rock, RigidBody{ .linearDamping = 0.0f, .gravityFactor = 0.0f });
        const Entity thrown{ original.registry(), rock };
        REQUIRE(physics::setLinearVelocity(thrown, THROW));
        auto text = save(original.world);
        original.run(4); // The saved world throws it once
        CHECK(near(physics::linearVelocity(thrown).value(), THROW));
        CHECK(near(thrown.get<Transform>().location, START + THROW * (3.0f * STEP), 1.0e-3f));

        // Saved again while it waits in the first restored world
        for (const bool again : { false, true })
        {
            CAPTURE(again);
            Fixture restored;
            const auto copy = restore(text, restored, thrown);
            AssetCache cache;
            std::get<physics::ConvexShape>(copy.get<Collider>().shape).mesh = cache.reserve<assets::CollisionMesh>(meshId);
            restored.world.begin();
            restored.run(3);
            REQUIRE_FALSE(restored.system().hasBody(copy));
            text = save(restored.world);
            restored.run(3);
            REQUIRE_FALSE(restored.system().hasBody(copy));

            (void)cache.fill(meshId, tetrahedron);
            restored.run(1);
            for (int step = 0; step < 3; ++step)
            {
                const auto velocity = physics::linearVelocity(copy);
                REQUIRE(velocity.has_value());
                CHECK(near(*velocity, THROW));
                restored.run(1);
            }
            CHECK(near(copy.get<Transform>().location, START + THROW * (3.0f * STEP), 1.0e-3f)); // It trails the four steps by one
        }
    }

    TEST_CASE("a restored body in flight whose mesh just loaded gets its saved motion back before the call that waited, also through another save")
    {
        constexpr assets::AssetId meshId{ 0x4d48 };
        const math::Float3 flight{ 0.0f, 6.0f, 0.0f };
        const auto tetrahedron = std::make_shared<assets::CollisionMesh>(assets::CollisionMesh{
            .positions = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } } });
        const auto ready = assets::AssetRef<assets::CollisionMesh>::ready(meshId, tetrahedron);
        Fixture original;
        original.world.begin();
        const auto rock = original.registry().create("Rock", START);
        original.registry().add<Collider>(rock, Collider{ .shape = physics::ConvexShape{ .mesh = ready } });
        original.registry().add<RigidBody>(rock, RigidBody{ .linearDamping = 0.0f, .gravityFactor = 0.0f });
        const Entity flying{ original.registry(), rock };
        REQUIRE(physics::setLinearVelocity(flying, flight));
        original.run(5);

        Fixture late;
        const auto waiting = restore(save(original.world), late, flying);
        AssetCache cache;
        std::get<physics::ConvexShape>(waiting.get<Collider>().shape).mesh = cache.reserve<assets::CollisionMesh>(meshId);
        late.world.begin();
        late.run(2);
        (void)cache.fill(meshId, tetrahedron);
        REQUIRE(physics::addImpulse(waiting, THROW)); // On 1 kg
        const auto text = save(late.world);
        late.run(1);
        CHECK(near(physics::linearVelocity(waiting).value(), flight + THROW));

        Fixture again;
        const auto copy = restore(text, again, waiting);
        std::get<physics::ConvexShape>(copy.get<Collider>().shape).mesh = ready;
        again.world.begin();
        again.run(1);
        CHECK(near(physics::linearVelocity(copy).value(), flight + THROW));
        CHECK(near(copy.get<Transform>().location, waiting.get<Transform>().location));
    }

    TEST_CASE("the calls a save kept are used up by the next step of the saved world and by the body made from them")
    {
        Fixture saved;
        saved.world.begin();
        const auto ball = saved.addBall();
        const auto character = saved.addCharacter();
        REQUIRE(physics::setLinearVelocity(ball, THROW));
        REQUIRE(physics::setLinearVelocity(character, THROW));
        const auto text = save(saved.world);
        CHECK_FALSE(ball.get<RigidBody>().askedMotion.empty());
        CHECK_FALSE(character.get<CharacterController>().askedMotion.empty());

        Fixture restored;
        const auto copy = restore(text, restored, ball);
        const Entity characterCopy{ restored.registry(), restored.registry().find(character.get<StableId>()) };
        CHECK(copy.get<RigidBody>().askedMotion == ball.get<RigidBody>().askedMotion);
        CHECK(characterCopy.get<CharacterController>().askedMotion == character.get<CharacterController>().askedMotion);
        restored.world.begin();
        CHECK(copy.get<RigidBody>().askedMotion.empty());
        CHECK(characterCopy.get<CharacterController>().askedMotion.empty());

        saved.run(1);
        CHECK(ball.get<RigidBody>().askedMotion.empty());
        CHECK(character.get<CharacterController>().askedMotion.empty());
        (void)save(saved.world); // Nothing waits any more
        CHECK(ball.get<RigidBody>().askedMotion.empty());
        CHECK(character.get<CharacterController>().askedMotion.empty());
    }

    TEST_CASE("a second save before the step holds nothing of the first that no longer counts")
    {
        Fixture saved;
        saved.world.begin();
        // A body in flight, saved before it is replaced
        const auto flying = saved.addBall();
        REQUIRE(physics::setLinearVelocity(flying, { 0.0f, 6.0f, 0.0f }));
        saved.run(2);
        // What was asked goes with the Collider
        const auto reshaped = saved.addBall();
        REQUIRE(physics::setLinearVelocity(reshaped, THROW));
        // A body that turns into a character
        const auto recast = saved.addBall();
        REQUIRE(physics::setLinearVelocity(recast, THROW));
        (void)save(saved.world);

        const auto collider = reshaped.get<Collider>();
        saved.registry().remove<Collider>(reshaped);
        saved.registry().add<Collider>(reshaped, collider);
        saved.registry().remove<RigidBody>(flying);
        saved.registry().add<RigidBody>(flying, RigidBody{});
        saved.registry().add<CharacterController>(recast);

        Fixture restored;
        const auto text = save(saved.world);
        CHECK(reshaped.get<RigidBody>().askedMotion.empty());
        CHECK(recast.get<RigidBody>().askedMotion.empty());
        CHECK_FALSE(recast.get<CharacterController>().askedMotion.empty());
        CHECK(flying.get<Collider>().physicsState.empty());
        const auto flyingCopy = restore(text, restored, flying);
        restored.world.begin();
        CHECK(physics::linearVelocity(flyingCopy) == math::Float3{ 0.0f });
        const Entity reshapedCopy{ restored.registry(), restored.registry().find(reshaped.get<StableId>()) };
        CHECK(physics::linearVelocity(reshapedCopy) == math::Float3{ 0.0f });
    }

    TEST_CASE("calls that can't be read back are dropped with one warning")
    {
        Fixture saved;
        saved.world.begin();
        const auto ball = saved.addBall();
        REQUIRE(physics::setLinearVelocity(ball, THROW));
        (void)save(saved.world);
        const auto good = ball.get<RigidBody>().askedMotion;
        auto damaged = good;
        damaged[damaged.size() / 2] = damaged[damaged.size() / 2] == 'A' ? 'B' : 'A';
        for (const auto& [name, text] : std::to_array<std::pair<std::string_view, std::string>>({
                 { "no base64", "not a call" },
                 { "too short", good.substr(0, 8) },
                 { "cut off", good.substr(0, good.size() - 8) },
                 { "damaged", damaged },
             }))
        {
            CAPTURE(name);
            Fixture restored;
            const auto copy = restored.addBall(RigidBody{ .initialVelocity = { 0.0f, 2.0f, 0.0f } });
            copy.get<RigidBody>().askedMotion = text;
            LogCapture capture;
            restored.world.begin();
            restored.run(2);
            CHECK(capture.warnings.size() == 1);
            CHECK(capture.count("'Ball' ignores what was asked of its body") == 1);
            CHECK(copy.get<RigidBody>().askedMotion.empty());
            CHECK(physics::linearVelocity(copy).value().y == doctest::Approx(2.0f).epsilon(0.01));
        }
    }
}
