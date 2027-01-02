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
using physics::Collider;
using physics::MotionType;
using physics::RigidBody;
using physics::SphereShape;

constexpr float STEP{ world::FixedStep::DEFAULT_STEP_SEC };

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

    auto addBox(const math::Float3& location, const math::Float3& halfExtents, std::optional<RigidBody> body) -> world::Entity
    {
        const auto entity = registry().create("Box", location);
        registry().add<Collider>(entity, Collider{ .shape = BoxShape{ .halfExtents = halfExtents } });
        if (body)
            registry().add<RigidBody>(entity, *body);
        return entity;
    }

    // A static floor whose top is at z = 0.
    auto addFloor() -> world::Entity { return addBox({ 0.0f, 0.0f, -0.5f }, { 10.0f, 10.0f, 0.5f }, std::nullopt); }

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

TEST_SUITE("physics::PhysicsSystem")
{
    TEST_CASE("rests a dynamic box dropped on a static box on top of it")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto box = fixture.addBox({ 0.0f, 0.0f, 3.0f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(240);

        const auto rested = fixture.location(box);
        CHECK(std::abs(rested.z - 0.5f) < 0.005f);
        CHECK(std::abs(rested.x) < 0.005f);
        CHECK(std::abs(rested.y) < 0.005f);
        // Its global transform follows within the frame: the TransformSystem runs after the write.
        CHECK(near(fixture.registry().get<GlobalTransform>(box).location(), rested, 1.0e-5f));
        CHECK(fixture.registry().has<DynamicTag>(box));
    }

    TEST_CASE("takes a falling body's untagged child along")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto crate = fixture.addBox({ 0.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, RigidBody{});
        const auto mesh = registry.create("Mesh", { 0.0f, 0.0f, 0.25f });
        REQUIRE(registry.setParent(mesh, crate));
        fixture.world.begin();
        fixture.run(60);

        const auto fallen = registry.get<GlobalTransform>(crate).location();
        CHECK(fallen.z < 8.0f);
        CHECK_FALSE(registry.has<DynamicTag>(mesh));
        CHECK(near(registry.get<GlobalTransform>(mesh).location(), fallen + math::Float3{ 0.0f, 0.0f, 0.25f }, 1.0e-4f));
    }

    TEST_CASE("falls with the world's gravity along the engine's down axis")
    {
        Fixture fixture;
        const auto ball = fixture.registry().create("Ball", { 0.0f, 0.0f, 10.0f });
        fixture.registry().add<Collider>(ball, Collider{ .shape = SphereShape{} });
        fixture.registry().add<RigidBody>(ball, RigidBody{ .linearDamping = 0.0f });
        fixture.world.begin();
        const auto gravity = physics::gravity(fixture.registry());
        REQUIRE(gravity);
        CHECK(gravity->z == doctest::Approx(-9.81f));
        fixture.run(60);

        // At alpha 0 the Transform shows the step before the last: 59 steps of 1/60 s of semi-implicit Euler,
        // 9.81 * (1 + 2 + ... + 59) / 3600
        const auto fallen = 10.0f - fixture.location(ball).z;
        CHECK(fallen == doctest::Approx(9.81f * 1770.0f / 3600.0f).epsilon(0.001));
        CHECK(std::abs(fixture.location(ball).x) < 1.0e-5f);
    }

    TEST_CASE("a falling body whose gravity factor is set to 0 stops accelerating")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 0.0f, 0.0f, 50.0f }, math::Float3{ 0.5f }, RigidBody{ .linearDamping = 0.0f });
        fixture.world.begin();
        fixture.run(30);
        const auto falling = physics::linearVelocity(Entity{ fixture.registry(), box });
        REQUIRE(falling);
        REQUIRE(falling->z < -4.0f);

        fixture.registry().get<RigidBody>(box).gravityFactor = 0.0f;
        fixture.run(30);
        CHECK(physics::linearVelocity(Entity{ fixture.registry(), box }) == *falling);

        fixture.registry().get<RigidBody>(box).gravityFactor = 1.0f;
        fixture.run(30);
        CHECK(physics::linearVelocity(Entity{ fixture.registry(), box })->z == doctest::Approx(2.0f * falling->z).epsilon(0.001));
    }

    TEST_CASE("a sleeping body whose gravity factor turns negative wakes and rises")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto box = fixture.addBox({ 0.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(240); // Resting long enough to sleep
        const auto rested = fixture.location(box);

        fixture.registry().get<RigidBody>(box).gravityFactor = -1.0f;
        fixture.run(60);
        CHECK(fixture.location(box).z > rested.z + 3.0f);
    }

    TEST_CASE("a sliding body stops sooner when it or the kinematic body below gets more friction")
    {
        Fixture fixture;
        const RigidBody ground{ .motionType = MotionType::Kinematic, .friction = 0.2f };
        const auto addLane = [&](float y) { return fixture.addBox({ 0.0f, y, -0.5f }, { 50.0f, 1.0f, 0.5f }, ground); };
        const auto addSlider = [&](float y) {
            return fixture.addBox({ 0.0f, y, 0.5f }, math::Float3{ 0.5f }, RigidBody{ .friction = 0.2f, .initialVelocity = { 5.0f, 0.0f, 0.0f } });
        };
        addLane(-3.0f);
        addLane(0.0f);
        const auto roughLane = addLane(3.0f);
        const auto smooth = addSlider(-3.0f);
        const auto rough = addSlider(0.0f);
        const auto onRough = addSlider(3.0f);
        fixture.world.begin();
        fixture.run(10);
        REQUIRE(fixture.location(rough).x == doctest::Approx(fixture.location(smooth).x).epsilon(0.01));

        fixture.registry().get<RigidBody>(rough).friction = 1.0f;
        fixture.registry().get<RigidBody>(roughLane).friction = 1.0f;
        fixture.run(300);
        CHECK(fixture.location(rough).x < fixture.location(smooth).x - 1.0f);
        CHECK(fixture.location(onRough).x < fixture.location(smooth).x - 1.0f);
    }

    TEST_CASE("a falling body bounces off the floor with the restitution it was given on the way")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto ball = fixture.registry().create("Ball", { 0.0f, 0.0f, 3.0f });
        fixture.registry().add<Collider>(ball, Collider{ .shape = SphereShape{} });
        fixture.registry().add<RigidBody>(ball);
        fixture.world.begin();
        fixture.run(10);

        fixture.registry().get<RigidBody>(ball).restitution = 0.8f;
        float highestRise = 0.0f;
        for (int frame = 0; frame < 60; ++frame)
        {
            fixture.run(1);
            highestRise = std::max(highestRise, physics::linearVelocity(Entity{ fixture.registry(), ball })->z);
        }
        CHECK(highestRise > 4.0f);
    }

    TEST_CASE("a flying body slows down by the damping it is given, a negative one counting as 0")
    {
        Fixture fixture;
        const auto box = fixture.addBox(
            { 0.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, RigidBody{ .linearDamping = -1.0f, .angularDamping = -1.0f, .gravityFactor = 0.0f });
        fixture.world.begin();
        REQUIRE(physics::setLinearVelocity(Entity{ fixture.registry(), box }, { 5.0f, 0.0f, 0.0f }));
        REQUIRE(physics::setAngularVelocity(Entity{ fixture.registry(), box }, { 0.0f, 0.0f, 2.0f }));
        const auto speed = [&] { return math::length(*physics::linearVelocity(Entity{ fixture.registry(), box })); };
        const auto spin = [&] { return math::length(*physics::angularVelocity(Entity{ fixture.registry(), box })); };
        const float kept = std::pow(59.0f / 60.0f, 60.0f); // By a second of damping 1: each step takes 1/60
        fixture.run(30);
        CHECK(speed() == doctest::Approx(5.0f));
        CHECK(spin() == doctest::Approx(2.0f));

        fixture.registry().get<RigidBody>(box).linearDamping = 1.0f;
        fixture.run(60);
        CHECK(speed() == doctest::Approx(5.0f * kept).epsilon(0.001));
        CHECK(spin() == doctest::Approx(2.0f));

        fixture.registry().get<RigidBody>(box).linearDamping = -2.0f;
        fixture.registry().get<RigidBody>(box).angularDamping = 1.0f;
        fixture.run(60);
        CHECK(speed() == doctest::Approx(5.0f * kept).epsilon(0.001));
        CHECK(spin() == doctest::Approx(2.0f * kept).epsilon(0.001));
    }

    TEST_CASE("moves a kinematic body with its entity")
    {
        // A dynamic box on a kinematic platform that rises by one metre in a second ends one metre higher.
        Fixture fixture;
        const auto platform = fixture.addBox({ 0.0f, 0.0f, -0.5f }, { 2.0f, 2.0f, 0.5f }, RigidBody{ .motionType = MotionType::Kinematic });
        const auto box = fixture.addBox({ 0.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        CHECK(fixture.registry().has<DynamicTag>(platform));
        fixture.run(30);
        const auto before = fixture.location(box).z;

        for (int frame = 1; frame <= 60; ++frame)
        {
            fixture.registry().get<Transform>(platform).location.z = -0.5f + static_cast<float>(frame) / 60.0f;
            fixture.world.update(STEP);
        }
        fixture.run(60);

        CHECK(fixture.location(platform).z == doctest::Approx(0.5f)); // The system leaves a kinematic Transform alone
        CHECK(std::abs(fixture.location(box).z - before - 1.0f) < 0.01f);
    }

    TEST_CASE("writes a parented body's pose in its parent's space")
    {
        Fixture fixture;
        // Turned a quarter around X: the child's local Y points down the world's Z, so its fall shows on local Y.
        const auto parent = fixture.registry().create("Parent", { 10.0f, 0.0f, 0.0f }, math::Quat::fromAxisAngle(math::worldRight, std::numbers::pi_v<float> / 2.0f));
        const auto child = fixture.registry().create("Child", { 1.0f, 0.0f, 0.0f });
        REQUIRE(fixture.registry().setParent(child, parent).has_value());
        fixture.registry().add<Collider>(child, Collider{ .shape = SphereShape{} });
        fixture.registry().add<RigidBody>(child, RigidBody{});
        fixture.world.begin();
        fixture.run(30);

        const auto local = fixture.location(child);
        const auto global = fixture.registry().get<GlobalTransform>(child).location();
        CHECK(global.x == doctest::Approx(11.0f));
        CHECK(std::abs(global.y) < 1.0e-4f);
        CHECK(global.z < -1.0f);
        CHECK(local.x == doctest::Approx(1.0f));
        CHECK(local.y == doctest::Approx(global.z).epsilon(1.0e-4));
        CHECK(std::abs(local.z) < 1.0e-4f);
        CHECK(fixture.registry().get<Transform>(child).scale == math::Float3{ 1.0f }); // Its scale stays its own
    }

    TEST_CASE("writes the pose halfway between two steps at alpha 0.5")
    {
        // Two worlds alike, one updated by whole steps and the other by one step and then a step and a half. At alpha 0
        // a frame shows the step before the last, so the whole-step world's second and third frames show steps one and two.
        auto drop = [](Fixture& fixture) {
            const auto box = fixture.addBox({ 0.0f, 0.0f, 5.0f }, math::Float3{ 0.5f }, RigidBody{});
            fixture.registry().get<Transform>(box).rotation = math::Quat::fromAxisAngle(math::worldForward, 0.3f);
            fixture.registry().get<RigidBody>(box).angularDamping = 0.0f;
            fixture.world.begin();
            return box;
        };
        Fixture whole;
        const auto wholeBox = drop(whole);
        whole.world.update(STEP);
        CHECK(whole.registry().get<Transform>(wholeBox).location.z == 5.0f); // Step zero: where it began
        whole.world.update(STEP);
        const auto first = whole.registry().get<Transform>(wholeBox);
        whole.world.update(STEP);
        const auto second = whole.registry().get<Transform>(wholeBox);
        REQUIRE(second.location.z < first.location.z);

        Fixture blended;
        const auto blendedBox = drop(blended);
        blended.world.update(STEP);
        blended.world.update(1.5f * STEP);
        REQUIRE(blended.world.time().alpha == doctest::Approx(0.5f));

        const auto& halfway = blended.registry().get<Transform>(blendedBox);
        CHECK(near(halfway.location, math::lerp(first.location, second.location, 0.5f), 1.0e-5f));
        const auto expected = math::slerp(first.rotation, second.rotation, 0.5f);
        CHECK(std::abs(math::dot(halfway.rotation, expected)) == doctest::Approx(1.0f).epsilon(1.0e-5));
    }

    TEST_CASE("makes an entity with a Collider and no RigidBody a static body")
    {
        Fixture fixture;
        const auto wall = fixture.addBox({ 0.0f, 0.0f, 4.0f }, math::Float3{ 1.0f }, std::nullopt);
        fixture.world.begin();
        fixture.run(30);
        CHECK(fixture.system().hasBody(wall));
        CHECK(fixture.location(wall) == math::Float3{ 0.0f, 0.0f, 4.0f });
        CHECK_FALSE(fixture.registry().has<DynamicTag>(wall));
    }

    TEST_CASE("gives no body to a RigidBody without a Collider")
    {
        Fixture fixture;
        const auto entity = fixture.registry().create("Body", { 0.0f, 0.0f, 4.0f });
        fixture.registry().add<RigidBody>(entity);
        fixture.world.begin();
        fixture.run(10);
        CHECK_FALSE(fixture.system().hasBody(entity));
        CHECK(fixture.location(entity).z == 4.0f);

        // A Collider added later gives it its body at the next step.
        fixture.registry().add<Collider>(entity);
        fixture.run(10);
        CHECK(fixture.system().hasBody(entity));
        CHECK(fixture.location(entity).z < 4.0f);
    }

    TEST_CASE("follows bodies added and removed after begin")
    {
        Fixture fixture;
        fixture.addFloor();
        fixture.world.begin();
        CHECK(fixture.system().bodyCount() == 1);

        const auto box = fixture.addBox({ 0.0f, 0.0f, 2.0f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.run(1);
        CHECK(fixture.system().bodyCount() == 2);

        fixture.registry().remove<RigidBody>(box); // Becomes static where it is
        fixture.run(1);
        const auto stopped = fixture.location(box);
        fixture.run(30);
        CHECK(fixture.location(box) == stopped);

        fixture.registry().destroyKeepingChildren(box);
        CHECK(fixture.system().bodyCount() == 1);
    }

    TEST_CASE("a body asleep on one that goes falls")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto shelf = fixture.addBox({ 0.0f, 0.0f, 2.0f }, { 1.0f, 1.0f, 0.1f }, std::nullopt);
        const auto lower = fixture.addBox({ 0.0f, 0.0f, 2.6f }, math::Float3{ 0.5f }, RigidBody{});
        const auto upper = fixture.addBox({ 0.0f, 0.0f, 3.6f }, math::Float3{ 0.5f }, RigidBody{});
        const auto elsewhere = fixture.addBox({ 5.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(300); // Five seconds: all of them sleep
        const auto rested = fixture.location(elsewhere);
        REQUIRE(fixture.location(lower).z > 2.5f);
        REQUIRE(fixture.location(upper).z > 3.5f);

        SUBCASE("when the entity below is destroyed")
        {
            fixture.registry().destroyKeepingChildren(shelf);
        }
        SUBCASE("when the entity below loses its Collider")
        {
            fixture.registry().remove<Collider>(shelf);
        }
        SUBCASE("when the entity below gets a smaller Collider")
        {
            fixture.registry().remove<Collider>(shelf);
            fixture.registry().add<Collider>(shelf, Collider{ .shape = BoxShape{ .halfExtents = math::Float3{ 0.01f } } });
            fixture.registry().get<Transform>(shelf).location.y = 9.0f;
        }
        fixture.run(120);
        CHECK(fixture.location(lower).z < 1.0f);
        CHECK(fixture.location(upper).z < 2.0f);
        CHECK(fixture.location(elsewhere) == rested);
    }

    TEST_CASE("a body asleep on a dynamic one that goes falls onto what is below")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto lower = fixture.addBox({ 0.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{});
        const auto upper = fixture.addBox({ 0.0f, 0.0f, 1.5f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(300);
        REQUIRE(fixture.location(upper).z > 1.4f);

        fixture.registry().destroyKeepingChildren(lower);
        fixture.run(120);
        CHECK(fixture.location(upper).z == doctest::Approx(0.5f).epsilon(0.01f));
    }

    TEST_CASE("scales the shape by the entity's global scale")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto box = fixture.addBox({ 0.0f, 0.0f, 3.0f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.registry().get<Transform>(box).scale = math::Float3{ 2.0f };
        fixture.world.begin();
        fixture.run(240);
        CHECK(std::abs(fixture.location(box).z - 1.0f) < 0.005f);
    }

    TEST_CASE("leaves the bodies alone in edit mode")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 0.0f, 0.0f, 3.0f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin(world::UpdateMode::Edit);
        for (int frame = 0; frame < 30; ++frame)
            fixture.world.update(STEP, world::UpdateMode::Edit);
        CHECK(fixture.system().bodyCount() == 0);
        CHECK(fixture.location(box).z == 3.0f);
    }

    TEST_CASE("keeps a flying ball's motion through a save game")
    {
        Fixture original;
        const auto ball = original.registry().create("Ball", { 0.0f, 0.0f, 10.0f });
        original.registry().add<Collider>(ball, Collider{ .shape = SphereShape{ .radius = 0.25f } });
        original.registry().add<RigidBody>(ball, RigidBody{ .linearDamping = 0.0f, .angularDamping = 0.0f });
        const auto ground = original.addFloor();
        original.world.begin();
        REQUIRE(physics::setLinearVelocity(Entity{ original.registry(), ball }, { 2.0f, -1.0f, 3.0f }));
        REQUIRE(physics::setAngularVelocity(Entity{ original.registry(), ball }, { 0.0f, 4.0f, 1.0f }));
        original.run(30);

        Fixture restored;
        saveAndRestore(original.world, restored.world);
        // The save game holds the motion; only the dynamic body has any
        const auto& saved = original.registry().get<RigidBody>(ball).saved;
        CHECK(saved.set);
        CHECK(math::length(saved.velocity) > 1.0f);
        CHECK(math::length(saved.angularVelocity) > 1.0f);
        const auto copy = restored.registry().find(original.registry().get<StableId>(ball));
        REQUIRE(copy);
        CHECK(restored.registry().get<RigidBody>(copy).saved.set);
        CHECK_FALSE(restored.registry().has<RigidBody>(restored.registry().find(original.registry().get<StableId>(ground))));

        restored.world.begin();
        CHECK_FALSE(restored.registry().get<RigidBody>(copy).saved.set); // Used up by the body it made
        original.run(60);
        restored.run(60);

        CHECK(near(restored.location(copy), original.location(ball), 1.0e-3f));
        CHECK(math::length(*physics::linearVelocity(Entity{ restored.registry(), copy }) - *physics::linearVelocity(Entity{ original.registry(), ball })) < 1.0e-3f);
        CHECK(math::length(*physics::angularVelocity(Entity{ restored.registry(), copy }) - *physics::angularVelocity(Entity{ original.registry(), ball })) < 1.0e-3f);
        const auto& rotation = restored.registry().get<Transform>(copy).rotation;
        const auto& expected = original.registry().get<Transform>(ball).rotation;
        CHECK(std::abs(math::dot(rotation, expected)) > 1.0f - 1.0e-5f);
    }

    TEST_CASE("keeps loading the golden save game of a flying box and a falling character, and writes the same text again")
    {
        std::ifstream file{ std::filesystem::path{ AEGIS_TEST_GOLDEN_DIR } / "moving_bodies.save", std::ios::binary };
        REQUIRE(file.good());
        const std::string text{ std::istreambuf_iterator<char>{ file }, {} };
        reflect::TypeRegistry types;
        REQUIRE(world::registerComponents(types).has_value());
        REQUIRE(physics::registerComponents(types).has_value());
        auto restore = [&types](const std::string& saved, world::World& world) {
            auto parsed = serialize::parseSaveGame(saved, types);
            REQUIRE(parsed.has_value());
            REQUIRE(serialize::restore(world, types, *parsed).has_value());
        };
        auto save = [&types](world::World& world) {
            auto saveGame = serialize::snapshot(world, types);
            REQUIRE(saveGame.has_value());
            return serialize::writeSaveGame(*saveGame).value();
        };

        Fixture fixture;
        auto& registry = fixture.registry();
        restore(text, fixture.world);
        // The file is of an older version, so its text differs from a save of today, which comes back the same
        const auto written = save(fixture.world);
        Fixture second;
        restore(written, second.world);
        CHECK(save(second.world) == written);

        const auto crate = registry.find(StableId{ 0x1cdc00fcfc7c07cd });
        const auto hero = registry.find(StableId{ 0x787d50bb40f23dc2 });
        const auto box = registry.find(StableId{ 0xb76d01220dc9874e });
        REQUIRE(crate);
        REQUIRE(hero);
        REQUIRE(box);

        const auto& body = registry.get<RigidBody>(crate);
        CHECK(body.motionType == MotionType::Dynamic);
        CHECK(body.mass == 4.0f);
        CHECK(body.friction == 0.5f);
        CHECK(body.restitution == 0.0f);
        CHECK(body.linearDamping == 0.0f);
        CHECK(body.angularDamping == 0.05f);
        CHECK(body.gravityFactor == 1.0f);
        CHECK(body.initialVelocity == math::Float3{ 0.0f }); // Came after the file was written
        CHECK(body.askedMotion.empty());                     // So did this
        const auto& controller = registry.get<physics::CharacterController>(hero);
        CHECK(controller.radius == 0.3f);
        CHECK(controller.height == 1.8f);
        CHECK(controller.maxSlope == math::radians(50.0f)); // In degrees in the file
        CHECK(controller.stepHeight == 0.3f);
        CHECK(controller.pushStrength == 100.0f);
        CHECK(controller.gravityFactor == 1.0f);
        CHECK(controller.layer.empty());
        CHECK_FALSE(controller.physicsState.empty());
        CHECK(controller.askedMotion.empty());
        for (const auto& [entity, halfExtents] : { std::pair{ crate, math::Float3{ 0.5f, 0.25f, 0.75f } }, std::pair{ box, math::Float3{ 10.0f, 10.0f, 0.5f } } })
        {
            const auto& collider = registry.get<Collider>(entity);
            const auto* shape = std::get_if<BoxShape>(&collider.shape);
            REQUIRE(shape);
            CHECK(shape->halfExtents == halfExtents);
            CHECK(collider.offset == math::Float3{ 0.0f });
            CHECK_FALSE(collider.sensor);
            CHECK(collider.layer.empty());
            CHECK_FALSE(collider.physicsState.empty());
        }
        CHECK(fixture.location(crate) == math::Float3{ 1.9666657f, 1.5166671f, 6.2646246f });
        CHECK(registry.get<Transform>(crate).rotation == math::Quat::fromXyzw(0.10072937f, 0.80583495f, 0.20145874f, 0.5476295f));
        CHECK(fixture.location(hero) == math::Float3{ -2.2749972f, 0.0f, 3.8146248f });
        CHECK(registry.get<Transform>(hero).rotation == math::Quat::identity());
        CHECK(fixture.location(box) == math::Float3{ 0.0f, 0.0f, -0.5f });
        CHECK(registry.get<Transform>(box).rotation == math::Quat::identity());
        for (const auto entity : { crate, hero, box })
            CHECK(registry.get<Transform>(entity).scale == math::Float3{ 1.0f });

        const auto crateMotion = registry.get<RigidBody>(crate).saved;
        CHECK(crateMotion.set);
        CHECK(near(crateMotion.velocity, { 2.0f, -1.0f, -1.905f }, 1.0e-3f));
        CHECK(near(crateMotion.angularVelocity, { 0.4876f, 3.9012f, 0.9753f }, 1.0e-3f));
        CHECK(near(crateMotion.location, { 2.0f, 1.5f, 6.2329f }, 1.0e-3f));
        CHECK(crateMotion.rotation == math::Quat::fromXyzw(0.10289699f, 0.8231759f, 0.20579398f, 0.5190785f));
        const auto heroMotion = registry.get<physics::CharacterController>(hero).saved;
        CHECK(heroMotion.set);
        CHECK(near(heroMotion.velocity, { 1.5f, 0.0f, -4.905f }, 1.0e-3f));
        CHECK(near(heroMotion.location, { -2.25f, 0.0f, 3.7329f }, 1.0e-3f));

        // They play on from it
        fixture.world.begin();
        CHECK(near(*physics::linearVelocity(Entity{ registry, crate }), crateMotion.velocity, 1.0e-4f));
        CHECK(near(*physics::angularVelocity(Entity{ registry, crate }), crateMotion.angularVelocity, 1.0e-4f));
        CHECK(near(*physics::linearVelocity(Entity{ registry, hero }), heroMotion.velocity, 1.0e-4f));
    }

    TEST_CASE("a restored body goes on with its saved motion, not its initial velocity, also without its physics state")
    {
        const RigidBody thrown{ .linearDamping = 0.0f, .gravityFactor = 0.0f, .initialVelocity = { 0.0f, 20.0f, 0.0f } };
        const math::Float3 turned{ 3.0f, 0.0f, 0.0f };
        Fixture original;
        const auto box = original.addBox({ 0.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, thrown);
        original.world.begin();
        original.run(10);
        REQUIRE(physics::setLinearVelocity(Entity{ original.registry(), box }, turned));
        original.run(10);

        for (const bool withState : { true, false })
        {
            CAPTURE(withState);
            Fixture restored;
            saveAndRestore(original.world, restored.world);
            const auto copy = restored.registry().find(original.registry().get<StableId>(box));
            REQUIRE(copy);
            CHECK(restored.registry().get<RigidBody>(copy).initialVelocity == thrown.initialVelocity);
            if (!withState)
                restored.registry().get<Collider>(copy).physicsState.clear();
            restored.world.begin();
            CHECK(near(*physics::linearVelocity(Entity{ restored.registry(), copy }), turned, 1.0e-4f));
            restored.run(1);
            CHECK(near(*physics::linearVelocity(Entity{ restored.registry(), copy }), turned, 1.0e-4f));
        }
    }

    TEST_CASE("starts a dynamic body with its initial velocity, in world space, from its first step")
    {
        const math::Float3 velocity{ 0.0f, 20.0f, 0.0f };
        const RigidBody thrown{ .linearDamping = 0.0f, .gravityFactor = 0.0f, .initialVelocity = velocity };
        const math::Float3 start{ 0.0f, 0.0f, 10.0f };
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto box = fixture.addBox(start, math::Float3{ 0.5f }, thrown);
        registry.get<Transform>(box).rotation = math::Quat::fromAxisAngle(math::worldUp, math::radians(90.0f));
        fixture.world.begin();
        CHECK(near(*physics::linearVelocity(Entity{ registry, box }), velocity, 1.0e-4f));
        fixture.run(1);
        CHECK(physics::overlapSphere(registry, start + velocity * STEP, 0.01f) == std::vector{ Entity{ registry, box } });
        // Its other side moved along too
        CHECK(physics::overlapSphere(registry, start - math::Float3{ 0.0f, 0.4f, 0.0f }, 0.01f).empty());
        fixture.run(59);
        CHECK(physics::overlapSphere(registry, start + velocity, 0.01f) == std::vector{ Entity{ registry, box } }); // 20 m in a second

        // One that comes while the world plays starts with it too
        const auto late = fixture.addBox(start, math::Float3{ 0.5f }, thrown);
        fixture.run(1);
        CHECK(near(*physics::linearVelocity(Entity{ registry, late }), velocity, 1.0e-4f));
        CHECK(physics::overlapSphere(registry, start + velocity * STEP, 0.01f) == std::vector{ Entity{ registry, late } });
    }

    TEST_CASE("limits an initial velocity above the physics' maximum")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 0.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, RigidBody{ .initialVelocity = { 4000.0f, 0.0f, 0.0f } });
        fixture.world.begin();
        const auto velocity = physics::linearVelocity(Entity{ fixture.registry(), box });
        REQUIRE(velocity.has_value());
        CHECK(velocity->x > 100.0f);
        CHECK(velocity->x < 4000.0f);
    }

    TEST_CASE("leaves a static or kinematic body with an initial velocity where it is")
    {
        for (const auto motionType : { MotionType::Static, MotionType::Kinematic })
        {
            CAPTURE(static_cast<int>(motionType));
            const math::Float3 start{ 0.0f, 0.0f, 10.0f };
            Fixture fixture;
            const auto box = fixture.addBox(start, math::Float3{ 0.5f }, RigidBody{ .motionType = motionType, .initialVelocity = { 0.0f, 20.0f, 0.0f } });
            fixture.world.begin();
            fixture.run(30);
            CHECK(fixture.location(box) == start);
            CHECK(physics::overlapSphere(fixture.registry(), start, 0.1f) == std::vector{ Entity{ fixture.registry(), box } });
            CHECK(physics::overlapSphere(fixture.registry(), start + math::Float3{ 0.0f, 1.0f, 0.0f }, 0.1f).empty());
        }
    }

    TEST_CASE("starts a body that replaces another at rest, and one that comes a step after the last went with its initial velocity")
    {
        const math::Float3 velocity{ 0.0f, 20.0f, 0.0f };
        const RigidBody thrown{ .linearDamping = 0.0f, .gravityFactor = 0.0f, .initialVelocity = velocity };
        const Collider collider{ .shape = SphereShape{} };
        const auto speed = [](Fixture& fixture, world::Entity entity) { return math::length(physics::linearVelocity(Entity{ fixture.registry(), entity }).value()); };

        Fixture fixture;
        auto& registry = fixture.registry();
        const auto box = fixture.addBox({ 0.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, thrown);
        fixture.world.begin();
        fixture.run(1);
        REQUIRE(speed(fixture, box) == doctest::Approx(20.0f));

        SUBCASE("a changed RigidBody")
        {
            registry.remove<RigidBody>(box);
            registry.add<RigidBody>(box, thrown);
            fixture.run(1);
            CHECK(speed(fixture, box) == 0.0f);
        }
        SUBCASE("a changed Collider, whose body goes at once")
        {
            registry.remove<Collider>(box);
            CHECK_FALSE(fixture.system().hasBody(box));
            registry.add<Collider>(box, collider);
            fixture.run(1);
            CHECK(speed(fixture, box) == 0.0f);
        }
        SUBCASE("a static body that turns dynamic")
        {
            const auto crate = fixture.addBox({ 5.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, std::nullopt);
            fixture.run(1);
            REQUIRE(fixture.system().hasBody(crate));
            registry.add<RigidBody>(crate, thrown);
            fixture.run(1);
            CHECK(speed(fixture, crate) == 0.0f);
        }
        SUBCASE("a Collider that comes back a step later")
        {
            registry.remove<Collider>(box);
            fixture.run(1);
            registry.add<Collider>(box, collider);
            fixture.run(1);
            CHECK(speed(fixture, box) == doctest::Approx(20.0f));
        }
    }

    TEST_CASE("restores a body whose Collider was changed just before the save at rest, as the saved world makes it")
    {
        const RigidBody thrown{ .linearDamping = 0.0f, .gravityFactor = 0.0f, .initialVelocity = { 0.0f, 20.0f, 0.0f } };
        Fixture original;
        const auto box = original.addBox({ 0.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, thrown);
        original.world.begin();
        original.run(10);
        original.registry().remove<Collider>(box);
        original.registry().add<Collider>(box, Collider{ .shape = SphereShape{} });

        Fixture restored;
        saveAndRestore(original.world, restored.world);
        const auto copy = restored.registry().find(original.registry().get<StableId>(box));
        REQUIRE(copy);
        restored.world.begin();
        original.run(10);
        restored.run(10);
        CHECK(physics::linearVelocity(Entity{ original.registry(), box }) == math::Float3{ 0.0f });
        CHECK(physics::linearVelocity(Entity{ restored.registry(), copy }) == math::Float3{ 0.0f });
        CHECK(near(restored.location(copy), original.location(box), 1.0e-4f));
    }

    TEST_CASE("steps a restored world exactly as the saved one, its boxes toppling")
    {
        Fixture original;
        // A body made and gone before the others shifts the IDs Jolt gives them: a restored world, which makes them in
        // another order, steps alike only if it gives them their saved IDs and solver state back
        const auto gone = original.addBox({ 8.0f, 8.0f, 0.5f }, math::Float3{ 0.5f }, std::nullopt);
        const auto ground = original.addFloor();
        std::vector<world::Entity> boxes;
        for (int i = 0; i < 4; ++i)
            boxes.push_back(original.addBox({ 0.3f * static_cast<float>(i), 0.0f, 0.5f + 1.05f * static_cast<float>(i) }, math::Float3{ 0.5f }, RigidBody{}));
        original.world.begin();
        original.registry().destroyKeepingChildren(gone);
        original.run(20);
        REQUIRE(physics::setLinearVelocity(Entity{ original.registry(), boxes.back() }, { 3.0f, 1.0f, 0.0f }));
        original.run(10); // Saved mid-topple: the boxes touch each other and the floor

        Fixture restored;
        saveAndRestore(original.world, restored.world);
        CHECK_FALSE(original.registry().get<Collider>(ground).physicsState.empty());
        restored.world.begin();
        original.run(90);
        restored.run(90);

        for (const auto box : boxes)
        {
            const auto copy = restored.registry().find(original.registry().get<StableId>(box));
            REQUIRE(copy);
            const auto location = restored.location(copy);
            const auto expected = original.location(box);
            CHECK(location.x == expected.x);
            CHECK(location.y == expected.y);
            CHECK(location.z == expected.z);
        }
    }

    TEST_CASE("restores a sleeping body whose gravity factor changed just before the save awake, as the saved world wakes it")
    {
        Fixture original;
        original.addFloor();
        const auto box = original.addBox({ 0.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{});
        original.world.begin();
        original.run(240); // Resting long enough to sleep
        const auto rested = original.location(box);
        original.registry().get<RigidBody>(box).gravityFactor = -1.0f;

        Fixture restored;
        saveAndRestore(original.world, restored.world);
        const auto copy = restored.registry().find(original.registry().get<StableId>(box));
        REQUIRE(copy);
        restored.world.begin();
        original.run(60);
        restored.run(60);
        CHECK(original.location(box).z > rested.z + 3.0f);
        CHECK(restored.location(copy) == original.location(box));
    }

    TEST_CASE("plays on from the saved motion when a body's physics state can't be read")
    {
        Fixture original;
        const auto box = original.addBox({ 0.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, RigidBody{ .linearDamping = 0.0f });
        original.world.begin();
        original.run(30);

        Fixture restored;
        saveAndRestore(original.world, restored.world);
        const auto copy = restored.registry().find(original.registry().get<StableId>(box));
        REQUIRE(copy);
        restored.registry().get<Collider>(copy).physicsState = "not a state";
        restored.world.begin();
        CHECK(restored.system().hasBody(copy));
        CHECK(restored.registry().get<Collider>(copy).physicsState.empty());
        original.run(10);
        restored.run(10);
        CHECK(near(restored.location(copy), original.location(box), 1.0e-3f));
    }

    TEST_CASE("clears the physics state a snapshot wrote at the next step")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 0.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(1);
        fixture.system().onSnapshot(fixture.registry());
        REQUIRE_FALSE(fixture.registry().get<Collider>(box).physicsState.empty());
        fixture.run(1);
        CHECK(fixture.registry().get<Collider>(box).physicsState.empty());
    }

    TEST_CASE("starts a body made after a snapshot from its Transform again")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 0.0f, 0.0f, 10.0f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(30);
        fixture.system().onSnapshot(fixture.registry());
        REQUIRE(fixture.registry().get<RigidBody>(box).saved.set);

        fixture.run(1);
        CHECK_FALSE(fixture.registry().get<RigidBody>(box).saved.set);
        // A changed RigidBody makes a new body where its Transform is, at rest
        fixture.registry().get<Transform>(box).location = { 5.0f, 0.0f, 10.0f };
        fixture.registry().remove<RigidBody>(box);
        fixture.registry().add<RigidBody>(box);
        fixture.run(1);
        CHECK(fixture.location(box).x == doctest::Approx(5.0f));
        CHECK(math::length(*physics::linearVelocity(Entity{ fixture.registry(), box })) < 0.2f);
    }

    TEST_CASE("physics::setGravity changes the world's gravity from the next step")
    {
        Fixture fixture;
        const auto ball = fixture.registry().create("Ball", { 0.0f, 0.0f, 10.0f });
        fixture.registry().add<Collider>(ball, Collider{ .shape = SphereShape{} });
        fixture.registry().add<RigidBody>(ball, RigidBody{ .linearDamping = 0.0f });
        fixture.world.begin();
        REQUIRE(physics::setGravity(fixture.registry(), { 0.0f, 0.0f, 9.81f }));
        CHECK(near(*physics::gravity(fixture.registry()), { 0.0f, 0.0f, 9.81f }, 1.0e-6f));
        fixture.run(10);
        CHECK(fixture.location(ball).z > 10.0f);
    }

    TEST_CASE("physics::gravity and physics::setGravity without a PhysicsSystem do nothing")
    {
        world::Registry registry;
        CHECK_FALSE(physics::gravity(registry));
        CHECK_FALSE(physics::setGravity(registry, { 0.0f, 0.0f, -1.0f }));
    }

    TEST_CASE("teleports a falling body at once, keeping its velocity and turning it by the rotation given")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 0.0f, 0.0f, 20.0f }, math::Float3{ 0.5f }, RigidBody{ .linearDamping = 0.0f });
        fixture.world.begin();
        fixture.run(30);
        const auto falling = physics::linearVelocity(Entity{ fixture.registry(), box });
        REQUIRE(falling.has_value());
        REQUIRE(falling->z < -4.0f);

        const math::Float3 destination{ 10.0f, -5.0f, 30.0f };
        const auto turn = math::Quat::fromAxisAngle(math::worldUp, 1.0f);
        const auto turned = [&](const math::Quat& rotation) { return std::abs(math::dot(rotation, turn)) > 1.0f - 1.0e-5f; };
        REQUIRE(physics::teleport(Entity{ fixture.registry(), box }, destination, turn));
        CHECK(fixture.location(box) == destination);
        CHECK(turned(fixture.registry().get<Transform>(box).rotation));
        CHECK(*physics::linearVelocity(Entity{ fixture.registry(), box }) == *falling);

        // No frame between the two places, halfway through a step or after it
        fixture.world.update(0.5f * STEP);
        CHECK(near(fixture.location(box), destination, 1.0e-5f));
        fixture.world.update(0.5f * STEP);
        CHECK(near(fixture.location(box), destination, 1.0e-5f));
        // It falls on from there
        fixture.run(1);
        const auto next = destination + (falling->z - 9.81f * STEP) * STEP * math::worldUp;
        CHECK(near(fixture.location(box), next, 1.0e-3f));
        CHECK(turned(fixture.registry().get<Transform>(box).rotation));

        // Without a rotation it keeps the one it has
        REQUIRE(physics::teleport(Entity{ fixture.registry(), box }, math::Float3{ 0.0f }));
        CHECK(turned(fixture.registry().get<Transform>(box).rotation));
        fixture.run(1);
        CHECK(turned(fixture.registry().get<Transform>(box).rotation));
    }

    TEST_CASE("teleports a kinematic body past a box between the two places")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto platform = fixture.addBox({ -5.0f, 0.0f, 0.6f }, math::Float3{ 0.5f }, RigidBody{ .motionType = MotionType::Kinematic });
        const auto between = fixture.addBox({ 0.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(30);
        const auto rested = fixture.location(between);

        // A script turned it in the same frame: it keeps that rotation
        const auto turn = math::Quat::fromAxisAngle(math::worldUp, 0.5f);
        fixture.registry().get<Transform>(platform).rotation = turn;
        const math::Float3 destination{ 5.0f, 0.0f, 0.6f };
        REQUIRE(physics::teleport(Entity{ fixture.registry(), platform }, destination));
        const auto overlapping = [&](const math::Float3& center) { return physics::overlapSphere(fixture.registry(), center, 0.1f); };
        CHECK(overlapping(destination) == std::vector{ Entity{ fixture.registry(), platform } });
        CHECK(overlapping({ -5.0f, 0.0f, 0.6f }).empty());

        fixture.run(30);
        CHECK(near(fixture.location(platform), destination, 1.0e-5f));
        CHECK(std::abs(math::dot(fixture.registry().get<Transform>(platform).rotation, turn)) == doctest::Approx(1.0f).epsilon(1.0e-5));
        CHECK(overlapping(destination) == std::vector{ Entity{ fixture.registry(), platform } });
        CHECK(near(fixture.location(between), rested, 1.0e-3f));
    }

    TEST_CASE("teleports a child entity to a place in the world")
    {
        for (const auto type : { MotionType::Dynamic, MotionType::Kinematic })
        {
            CAPTURE(std::to_underlying(type));
            Fixture fixture;
            const auto parent = fixture.registry().create("Parent", { 10.0f, 0.0f, 0.0f }, math::Quat::fromAxisAngle(math::worldRight, std::numbers::pi_v<float> / 2.0f));
            fixture.registry().get<Transform>(parent).scale = math::Float3{ 2.0f };
            const auto child = fixture.registry().create("Child", { 1.0f, 0.0f, 0.0f });
            REQUIRE(fixture.registry().setParent(child, parent).has_value());
            fixture.registry().add<Collider>(child, Collider{ .shape = SphereShape{} });
            fixture.registry().add<RigidBody>(child, RigidBody{ .motionType = type, .gravityFactor = 0.0f });
            fixture.world.begin();
            fixture.run(5);

            // The parent's local Y points up in the world, its local Z along the world's -Y
            const math::Float3 destination{ 14.0f, 6.0f, 8.0f };
            const math::Float3 local{ 2.0f, 4.0f, -3.0f };
            REQUIRE(physics::teleport(Entity{ fixture.registry(), child }, destination));
            CHECK(near(fixture.location(child), local, 1.0e-4f));
            fixture.run(5);
            CHECK(near(fixture.location(child), local, 1.0e-4f));
            CHECK(near(fixture.registry().get<GlobalTransform>(child).location(), destination, 1.0e-4f));
            CHECK(near(fixture.registry().get<Transform>(child).scale, math::Float3{ 1.0f }, 1.0e-6f));
            CHECK(physics::overlapSphere(fixture.registry(), destination, 0.1f) == std::vector{ Entity{ fixture.registry(), child } });
        }
    }

    TEST_CASE("teleports nothing without a body that can move")
    {
        const math::Float3 start{ 1.0f, 2.0f, 3.0f };
        const math::Float3 destination{ 0.0f, 0.0f, 8.0f };
        Fixture fixture;
        const auto wall = fixture.addBox(start, math::Float3{ 0.5f }, std::nullopt);
        const auto box = fixture.addBox({ 5.0f, 0.0f, 3.0f }, math::Float3{ 0.5f }, RigidBody{ .gravityFactor = 0.0f });
        const auto bare = fixture.registry().create("Bare", start);
        CHECK_FALSE(physics::teleport(Entity{ fixture.registry(), box }, destination)); // Before the world begins
        CHECK(fixture.location(box) == math::Float3{ 5.0f, 0.0f, 3.0f });

        fixture.world.begin();
        CHECK_FALSE(physics::teleport(Entity{ fixture.registry(), wall }, destination));
        CHECK(fixture.location(wall) == start);
        CHECK(physics::overlapSphere(fixture.registry(), start, 0.1f) == std::vector{ Entity{ fixture.registry(), wall } });
        CHECK_FALSE(physics::teleport(Entity{ fixture.registry(), bare }, destination));
        CHECK(fixture.location(bare) == start);

        world::World empty;
        const auto alone = empty.registry().create("Alone", start);
        empty.registry().add<Collider>(alone, Collider{});
        empty.registry().add<RigidBody>(alone, RigidBody{});
        empty.begin();
        CHECK_FALSE(physics::teleport(Entity{ empty.registry(), alone }, destination));
        CHECK(empty.registry().get<Transform>(alone).location == start);
    }

    TEST_CASE("wakes the box asleep on a platform that is teleported away")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto platform = fixture.addBox({ 0.0f, 0.0f, 2.0f }, { 1.0f, 1.0f, 0.1f }, RigidBody{ .motionType = MotionType::Kinematic });
        const auto box = fixture.addBox({ 0.0f, 0.0f, 2.6f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(300); // Resting long enough to sleep
        REQUIRE(fixture.location(box).z > 2.5f);

        // A restored world wakes it alike, though its sleeping bodies reported no contact yet
        Fixture restored;
        saveAndRestore(fixture.world, restored.world);
        restored.world.begin();
        restored.run(5);
        const auto fall = [&](Fixture& world) {
            const auto find = [&](world::Entity entity) { return world.registry().find(fixture.registry().get<StableId>(entity)); };
            REQUIRE(physics::teleport(Entity{ world.registry(), find(platform) }, { 6.0f, 0.0f, 2.0f }));
            world.run(120);
            return world.location(find(box));
        };
        const auto fallen = fall(fixture);
        CHECK(fallen.z == doctest::Approx(0.5f).epsilon(0.02));
        CHECK(fall(restored) == fallen);
    }

    TEST_CASE("teleports a body while the world's time stands still")
    {
        Fixture fixture;
        const auto box = fixture.addBox({ 0.0f, 0.0f, 20.0f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(10);
        fixture.world.setTimeScale(0.0f);
        const math::Float3 destination{ 3.0f, 0.0f, 5.0f };
        REQUIRE(physics::teleport(Entity{ fixture.registry(), box }, destination));
        fixture.run(5);
        CHECK(near(fixture.location(box), destination, 1.0e-5f));

        fixture.world.setTimeScale(1.0f);
        fixture.run(10);
        CHECK(fixture.location(box).x == doctest::Approx(3.0f));
        CHECK(fixture.location(box).z < 4.9f);
    }

    TEST_CASE("removes every body when the entities are cleared")
    {
        Fixture fixture;
        fixture.addFloor();
        fixture.world.begin();
        REQUIRE(fixture.system().bodyCount() == 1);
        auto& system = fixture.system();
        fixture.registry().clear(); // Each Collider's destroy signal removes its body
        CHECK(system.bodyCount() == 0);
    }
}
