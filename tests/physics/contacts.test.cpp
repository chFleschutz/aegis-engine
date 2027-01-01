#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.physics;
import aegis.reflect;
import aegis.scripting;
import aegis.world;
import test_support;

namespace
{
using namespace aegis;
using physics::BoxShape;
using physics::Collider;
using physics::ContactBegin;
using physics::ContactEnd;
using physics::MotionType;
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

    // Updates the world once by one fixed step and keeps the events it can read: the previous update's.
    void update()
    {
        world.update(STEP);
        std::ranges::copy(registry().events().read<ContactBegin>(), std::back_inserter(begins));
        std::ranges::copy(registry().events().read<ContactEnd>(), std::back_inserter(ends));
    }

    void run(int frames)
    {
        for (int frame = 0; frame < frames; ++frame)
            update();
    }
};

auto near(const math::Float3& a, const math::Float3& b, float tolerance) -> bool
{
    return math::length(a - b) <= tolerance;
}

// Counts the ContactBegin events that name its entity, per update.
struct ContactCounter : scripting::Script
{
    std::vector<std::size_t> counts;

    void onUpdate(scripting::ScriptContext& context, float) override
    {
        const auto self = context.entity();
        counts.push_back(static_cast<std::size_t>(std::ranges::count_if(context.events<ContactBegin>(), [self](const ContactBegin& contact) {
            return contact.a == self || contact.b == self;
        })));
    }
};

// Keeps the contacts of its entity that one of its hooks reads.
struct ContactReader : scripting::Script
{
    bool readInStep{ false }; // In onFixedUpdate instead of onUpdate
    std::vector<physics::Contact> began;
    std::vector<Entity> ended;

    void onUpdate(scripting::ScriptContext& context, float) override
    {
        if (!readInStep)
            read(context.entity());
    }

    void onFixedUpdate(scripting::ScriptContext& context, float) override
    {
        if (readInStep)
            read(context.entity());
    }

private:
    void read(Entity entity)
    {
        began.append_range(physics::contactsBegan(entity));
        ended.append_range(physics::contactsEnded(entity));
    }
};
}

TEST_SUITE("physics::ContactBegin and physics::ContactEnd")
{
    TEST_CASE("sends one begin and no end for a box that falls onto the floor and sleeps there")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto box = fixture.addBox({ 0.0f, 0.0f, 1.5f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(300); // Five seconds: it lands and falls asleep

        REQUIRE(fixture.begins.size() == 1);
        const auto& contact = fixture.begins.front();
        CHECK(contact.a == floor); // Created first: the lower ID
        CHECK(contact.b == box);
        CHECK(near(contact.normal, math::world::up<float>, 1.0e-3f));
        CHECK(std::abs(contact.point.z) < 0.05f);
        CHECK(std::abs(contact.point.x) < 0.5f);
        CHECK(fixture.ends.empty());
    }

    TEST_CASE("sends one begin and one end for two boxes that touch and part")
    {
        Fixture fixture;
        const auto paddle = fixture.addBox({ -2.0f, 0.0f, 0.0f }, math::Float3{ 0.5f }, RigidBody{ .motionType = MotionType::Kinematic });
        const auto box = fixture.addBox(math::Float3{ 0.0f }, math::Float3{ 0.5f }, RigidBody{ .linearDamping = 0.0f, .gravityFactor = 0.0f });
        fixture.world.begin();

        // The paddle moves 1.5 m along X at 1 m/s, hitting the box after 1 m and pushing it, then stops; the box
        // slides on and away from it.
        for (int frame = 1; frame <= 90; ++frame)
        {
            fixture.registry().get<Transform>(paddle).location.x = -2.0f + static_cast<float>(frame) / 60.0f;
            fixture.update();
        }
        CHECK(fixture.begins.size() == 1);
        CHECK(fixture.ends.empty());
        fixture.run(120);

        REQUIRE(fixture.begins.size() == 1);
        CHECK(fixture.begins.front().a == paddle);
        CHECK(fixture.begins.front().b == box);
        CHECK(near(fixture.begins.front().normal, math::world::right<float>, 1.0e-3f));
        REQUIRE(fixture.ends.size() == 1);
        CHECK(fixture.ends.front().a == paddle);
        CHECK(fixture.ends.front().b == box);
        CHECK(fixture.registry().get<Transform>(box).location.x > 1.5f);
    }

    TEST_CASE("ends the contacts of a body whose entity is destroyed or loses its Collider")
    {
        Fixture fixture;
        const auto floor = fixture.addFloor();
        const auto destroyed = fixture.addBox({ -2.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{});
        const auto stripped = fixture.addBox({ 2.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{});
        fixture.world.begin();
        fixture.run(60);
        REQUIRE(fixture.begins.size() == 2);
        REQUIRE(fixture.ends.empty());

        fixture.registry().destroyKeepingChildren(destroyed);
        fixture.registry().remove<Collider>(stripped);
        fixture.run(2);

        REQUIRE(fixture.ends.size() == 2);
        CHECK(fixture.ends[0].a == floor);
        CHECK(fixture.ends[0].b == destroyed);
        CHECK(fixture.ends[1].a == floor);
        CHECK(fixture.ends[1].b == stripped);
        CHECK(fixture.begins.size() == 2);
    }

    TEST_CASE("sends no events for bodies that never touch")
    {
        Fixture fixture;
        fixture.addFloor();
        fixture.addBox({ 0.0f, 0.0f, 5.0f }, math::Float3{ 0.5f }, RigidBody{ .gravityFactor = 0.0f });
        fixture.world.begin();
        fixture.run(60);

        CHECK(fixture.begins.empty());
        CHECK(fixture.ends.empty());
    }

    TEST_CASE("sends begin then end for a dynamic box that falls through a static sensor")
    {
        Fixture fixture;
        const auto sensor = fixture.addBox({ 0.0f, 0.0f, 2.0f }, math::Float3{ 1.0f }, std::nullopt);
        fixture.registry().get<Collider>(sensor).sensor = true;
        const auto box = fixture.addBox({ 0.0f, 0.0f, 5.0f }, math::Float3{ 0.25f }, RigidBody{});
        fixture.world.begin();

        // It falls 1.75 m to the sensor's top (z = 3) in about 0.6 s, through it and on down.
        fixture.run(30);
        CHECK(fixture.begins.empty());
        fixture.run(90);

        REQUIRE(fixture.begins.size() == 1);
        CHECK(fixture.begins.front().a == sensor);
        CHECK(fixture.begins.front().b == box);
        REQUIRE(fixture.ends.size() == 1);
        CHECK(fixture.ends.front().a == sensor);
        CHECK(fixture.ends.front().b == box);
        CHECK(fixture.registry().get<Transform>(box).location.z < 0.0f); // Fell through it
    }

    TEST_CASE("reports a kinematic sensor moved over a resting box, which it leaves where it is")
    {
        Fixture fixture;
        fixture.addFloor();
        const auto box = fixture.addBox({ 0.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{});
        const auto sensor = fixture.addBox({ -3.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{ .motionType = MotionType::Kinematic });
        fixture.registry().get<Collider>(sensor).sensor = true;
        fixture.world.begin();
        fixture.run(120); // The box settles on the floor
        const auto rest = fixture.registry().get<Transform>(box).location;
        fixture.begins.clear();
        REQUIRE(fixture.ends.empty());

        // The sensor sweeps 6 m along X at 2 m/s, through the box.
        for (int frame = 1; frame <= 180; ++frame)
        {
            fixture.registry().get<Transform>(sensor).location.x = -3.0f + 2.0f * static_cast<float>(frame) / 60.0f;
            fixture.update();
        }
        fixture.run(2);

        REQUIRE(fixture.begins.size() == 1);
        CHECK(fixture.begins.front().a == box);
        CHECK(fixture.begins.front().b == sensor);
        REQUIRE(fixture.ends.size() == 1);
        CHECK(near(fixture.registry().get<Transform>(box).location, rest, 1.0e-3f));
    }

    TEST_CASE("reaches a script in the update after the step where two bodies touch")
    {
        reflect::TypeRegistry types;
        REQUIRE(scripting::registerScript<ContactCounter>(types, "ContactCounter"));
        world::World world;
        world.addSystem<scripting::ScriptSystem>(); // The engine's order: scripts, then physics
        world.addSystem<physics::PhysicsSystem>();
        world.addSystem<world::TransformSystem>();

        auto& registry = world.registry();
        const auto floor = registry.create("Floor", { 0.0f, 0.0f, -0.5f });
        registry.add<Collider>(floor, Collider{ .shape = BoxShape{ .halfExtents = { 10.0f, 10.0f, 0.5f } } });
        const auto box = registry.create("Box", { 0.0f, 0.0f, 0.5f }); // Resting on the floor from the start
        registry.add<Collider>(box, Collider{});
        registry.add<RigidBody>(box, RigidBody{});
        auto script = scripting::attachScript(registry, types, box, "ContactCounter");
        REQUIRE(script);
        const auto& counter = *static_cast<ContactCounter*>(*script);

        world.begin();
        for (int frame = 0; frame < 3; ++frame)
            world.update(STEP);

        // The first update's step finds the contact; the script reads it during the second.
        CHECK(counter.counts == std::vector<std::size_t>{ 0, 1, 0 });
    }
}

TEST_SUITE("physics::contactsBegan and physics::contactsEnded")
{
    TEST_CASE("give both sides of a contact the other and a normal toward itself, once, in every hook at any frame rate")
    {
        for (const int updatesPerSecond : { 30, 144 })
        {
            for (const bool readInStep : { false, true })
            {
                CAPTURE(updatesPerSecond);
                CAPTURE(readInStep);
                reflect::TypeRegistry types;
                REQUIRE(scripting::registerScript<ContactReader>(types, "ContactReader"));
                world::World world;
                world.addSystem<scripting::ScriptSystem>(); // The engine's order: scripts, then physics
                world.addSystem<physics::PhysicsSystem>();
                world.addSystem<world::TransformSystem>();
                auto& registry = world.registry();

                const auto add = [&](const math::Float3& location, const math::Float3& halfExtents) {
                    const Entity entity{ registry, registry.create("Box", location) };
                    entity.add<Collider>(Collider{ .shape = BoxShape{ .halfExtents = halfExtents } });
                    return entity;
                };
                const auto attach = [&](Entity entity) -> ContactReader& {
                    auto script = scripting::attachScript(registry, types, entity, "ContactReader");
                    REQUIRE(script);
                    auto& reader = *static_cast<ContactReader*>(*script);
                    reader.readInStep = readInStep;
                    return reader;
                };
                const auto floor = add({ 0.0f, 0.0f, -0.5f }, { 10.0f, 10.0f, 0.5f }); // Created first: the events' 'a'
                const auto box = add({ 0.0f, 0.0f, 1.0f }, math::Float3{ 0.5f });
                box.add<RigidBody>();
                const auto& floorReader = attach(floor);
                const auto& boxReader = attach(box);

                const auto runOneSecond = [&] {
                    for (int update = 0; update < updatesPerSecond; ++update)
                        world.update(1.0f / static_cast<float>(updatesPerSecond));
                };
                world.begin();
                runOneSecond(); // It falls 0.5 m

                REQUIRE(floorReader.began.size() == 1);
                CHECK(floorReader.began[0].other == box);
                CHECK(near(floorReader.began[0].normal, -math::world::up<float>, 1.0e-3f));
                REQUIRE(boxReader.began.size() == 1);
                CHECK(boxReader.began[0].other == floor);
                CHECK(near(boxReader.began[0].normal, math::world::up<float>, 1.0e-3f));
                CHECK(boxReader.began[0].point == floorReader.began[0].point);
                CHECK(std::abs(boxReader.began[0].point.z) < 0.05f);
                CHECK(floorReader.ended.empty());
                CHECK(boxReader.ended.empty());

                REQUIRE(physics::setLinearVelocity(Entity{ registry, box }, { 0.0f, 0.0f, 20.0f })); // In the air for 4 s
                runOneSecond();
                CHECK(floorReader.ended == std::vector{ box });
                CHECK(boxReader.ended == std::vector{ floor });
                CHECK(floorReader.began.size() == 1);
                CHECK(boxReader.began.size() == 1);
            }
        }
    }

    TEST_CASE("list an entity destroyed before the read, which is then false, and leave out the contacts of others")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const Entity floor{ registry, fixture.addFloor() };
        const Entity destroyed{ registry, fixture.addBox({ -2.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{}) }; // Both rest on the floor
        const Entity kept{ registry, fixture.addBox({ 2.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{}) };
        fixture.world.begin();
        fixture.world.update(STEP); // Its step finds the contacts
        registry.destroy(destroyed);
        fixture.world.update(STEP);

        const auto contacts = physics::contactsBegan(floor);
        REQUIRE(contacts.size() == 2);
        CHECK(contacts[0].other == destroyed);
        CHECK_FALSE(contacts[0].other);
        CHECK(near(contacts[0].normal, -math::world::up<float>, 1.0e-3f));
        CHECK(contacts[1].other == kept);
        CHECK(contacts[1].other);

        const auto ended = physics::contactsEnded(floor);
        REQUIRE(ended.size() == 1);
        CHECK(ended[0] == destroyed);
        CHECK_FALSE(ended[0]);

        const auto keptContacts = physics::contactsBegan(kept);
        REQUIRE(keptContacts.size() == 1);
        CHECK(keptContacts[0].other == floor);
        CHECK(physics::contactsEnded(kept).empty());
    }

    TEST_CASE("give nothing for an entity that is null or gone, without a warning")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        fixture.addFloor();
        const Entity gone{ registry, fixture.addBox({ 0.0f, 0.0f, 0.5f }, math::Float3{ 0.5f }, RigidBody{}) };
        fixture.world.begin();
        fixture.world.update(STEP);
        registry.destroy(gone);
        fixture.world.update(STEP);
        REQUIRE(registry.events().read<ContactBegin>().size() == 1);
        REQUIRE(registry.events().read<ContactEnd>().size() == 1);

        const test_support::LogCapture capture;
        for (const auto entity : { gone, Entity{ registry, {} }, Entity{} })
        {
            CHECK(physics::contactsBegan(entity).empty());
            CHECK(physics::contactsEnded(entity).empty());
        }
        CHECK(capture.warnings.empty());
    }
}
