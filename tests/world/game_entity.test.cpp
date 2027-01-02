#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.world;
import test_support;

namespace math = aegis::math;

namespace
{
using aegis::Entity;
using aegis::Name;
using aegis::Transform;
using aegis::world::Registry;
using aegis::world::World;
using test_support::LogCapture;

struct Health
{
    int points{ 100 };
};

struct Burning
{
};

template<typename T>
concept Gettable = requires(Entity entity) { entity.get<T>(); };
template<typename T>
concept TryGettable = requires(Entity entity) { entity.tryGet<T>(); };
template<typename T>
concept GetOrAddable = requires(Entity entity) { entity.getOrAdd<T>(); };
template<typename T>
concept Removable = requires(Entity entity) { entity.remove<T>(); };

static_assert(Gettable<Health> && TryGettable<Health> && GetOrAddable<Health>);
static_assert(!Gettable<Burning> && !TryGettable<Burning> && !GetOrAddable<Burning>);
static_assert(Removable<Health> && Removable<Burning>);
static_assert(!Removable<Transform> && !Removable<Name>);
static_assert(std::is_trivially_copyable_v<Entity>);
static_assert(std::is_convertible_v<Entity, aegis::world::Entity>);
static_assert(!std::is_convertible_v<aegis::world::Entity, Entity>);

// A world with Root > (Arm > Hand, Leg), one entity that is gone, and a null Entity of each kind
struct Fixture
{
    Fixture()
    {
        REQUIRE(arm.setParent(root));
        REQUIRE(hand.setParent(arm));
        REQUIRE(leg.setParent(root));
        world.registry().destroy(gone);
    }

    auto create(const std::string& name) -> Entity { return Entity{ world.registry(), world.registry().create(name) }; }

    // Those that name no living entity
    auto nobodies() const -> std::vector<Entity> { return { gone, null, Entity{} }; }

    World world;
    Entity root{ create("Root") };
    Entity arm{ create("Arm") };
    Entity hand{ create("Hand") };
    Entity leg{ create("Leg") };
    Entity gone{ create("Gone") };
    Entity null{ world.registry(), {} };
};

using Entities = std::vector<Entity>;
}

TEST_SUITE("Entity")
{
    TEST_CASE("is true while the entity is alive")
    {
        Fixture f;
        CHECK(f.root);
        for (const auto nobody : f.nobodies())
            CHECK_FALSE(nobody);

        f.world.registry().destroy(f.leg);
        CHECK_FALSE(f.leg);
        const auto next = f.create("Next"); // Takes the slot
        CHECK(next);
        CHECK_FALSE(f.leg);
        CHECK(next != f.leg);
    }

    TEST_CASE("knows its registry and ID, and converts to the ID")
    {
        Fixture f;
        CHECK(&f.root.registry() == &f.world.registry());
        CHECK(&f.gone.registry() == &f.world.registry());
        CHECK(&f.null.registry() == &f.world.registry());
        const aegis::world::Entity id = f.root;
        CHECK(id == f.root.id());
        CHECK(f.world.registry().get<Name>(f.root).name == "Root"); // As an argument
        CHECK_FALSE(f.null.id());
        CHECK_FALSE(Entity{}.id());
    }

    TEST_CASE("has, get, tryGet, add, getOrAdd and remove reach its components")
    {
        Fixture f;
        CHECK_FALSE(f.root.has<Health>());
        CHECK(f.root.tryGet<Health>() == nullptr);
        f.root.remove<Health>(); // It has none: nothing

        auto& health = f.root.add<Health>(7);
        CHECK(health.points == 7);
        CHECK(f.root.has<Health, Transform>());
        CHECK_FALSE(f.root.has<Health, Burning>());
        CHECK(&f.root.get<Health>() == &health);
        CHECK(f.root.tryGet<Health>() == &health);
        CHECK(&f.root.getOrAdd<Health>() == &health);
        CHECK(f.arm.getOrAdd<Health>().points == 100);

        const Entity constant = f.root;
        constant.get<Health>().points = 8; // Like a pointer
        CHECK(f.world.registry().get<Health>(f.root).points == 8);

        f.root.remove<Health>();
        CHECK_FALSE(f.root.has<Health>());
    }

    TEST_CASE("add and remove take a tag")
    {
        Fixture f;
        static_assert(std::is_void_v<decltype(f.root.add<Burning>())>);
        f.root.add<Burning>();
        CHECK(f.root.has<Burning>());
        f.root.remove<Burning>();
        CHECK_FALSE(f.root.has<Burning>());
        f.root.remove<Burning>();
    }

    TEST_CASE("one that is gone or null has no components and loses none")
    {
        Fixture f;
        for (const auto nobody : f.nobodies())
        {
            CHECK_FALSE(nobody.has<Transform>());
            CHECK_FALSE(nobody.has<Burning>());
            CHECK(nobody.tryGet<Transform>() == nullptr);
            nobody.remove<Health>();
            nobody.remove<Burning>();
        }
    }

    TEST_CASE("name is the entity's, or empty for one that is gone or null")
    {
        Fixture f;
        CHECK(f.hand.name() == "Hand");
        for (const auto nobody : f.nobodies())
            CHECK(nobody.name().empty());
    }

    TEST_CASE("worldLocation is right before the TransformSystem has run")
    {
        Fixture f;
        f.root.get<Transform>() = { .location = { 10.0f, 0.0f, 0.0f }, .scale = math::Float3{ 2.0f } };
        f.arm.get<Transform>().location = { 1.0f, 2.0f, 3.0f };
        CHECK(f.arm.worldLocation() == math::Float3{ 12.0f, 4.0f, 6.0f });
        CHECK(f.arm.get<aegis::GlobalTransform>().location() == math::Float3{ 0.0f }); // Not computed yet
    }

    TEST_CASE("worldLocation of one that is gone or null is the origin, with one warning")
    {
        Fixture f;
        const LogCapture log;
        for (int call = 0; call < 10; ++call)
        {
            for (const auto nobody : f.nobodies())
                CHECK(nobody.worldLocation() == math::Float3{ 0.0f });
        }
        CHECK(log.count("Cannot tell a world location") == 3);
    }

    TEST_CASE("parent, children and subtree walk the hierarchy")
    {
        Fixture f;
        CHECK(f.hand.parent() == f.arm);
        CHECK(f.root.children() == Entities{ f.arm, f.leg });
        CHECK(f.hand.children().empty());
        CHECK(f.root.subtree() == Entities{ f.root, f.arm, f.hand, f.leg });
        CHECK(f.hand.subtree() == Entities{ f.hand });

        CHECK_FALSE(f.root.parent());
        CHECK(&f.root.parent().registry() == &f.world.registry()); // A null one that still knows its world
        for (const auto nobody : f.nobodies())
        {
            CHECK(nobody.parent() == Entity{});
            CHECK(nobody.children().empty());
            CHECK(nobody.subtree().empty());
        }
    }

    TEST_CASE("a loop over the children or the subtree may destroy and move them")
    {
        Fixture f;
        for (const auto child : f.root.children())
            CHECK(child.setParent({}));
        CHECK(f.root.children().empty());
        REQUIRE(f.arm.setParent(f.root));
        REQUIRE(f.leg.setParent(f.root));
        for (const auto entity : f.root.subtree())
        {
            if (entity)
                f.world.registry().destroy(entity);
        }
        CHECK(f.world.registry().entityCount() == 0);
    }

    TEST_CASE("firstWith finds itself or the first entity below it, depth first")
    {
        Fixture f;
        CHECK_FALSE(f.root.firstWith<Health>());
        CHECK(&f.root.firstWith<Health>().registry() == &f.world.registry());
        f.leg.add<Health>();
        CHECK(f.root.firstWith<Health>() == f.leg);
        f.hand.add<Health>();
        CHECK(f.root.firstWith<Health>() == f.hand); // Below the first child, so before the second
        f.root.add<Health>();
        CHECK(f.root.firstWith<Health>() == f.root);
        f.hand.add<Burning>();
        CHECK(f.root.firstWith<Burning>() == f.hand);
        CHECK_FALSE(f.leg.firstWith<Burning>());
        for (const auto nobody : f.nobodies())
            CHECK_FALSE(nobody.firstWith<Transform>());
    }

    TEST_CASE("setParent moves it last below the parent, and to the roots for a null one of either kind")
    {
        Fixture f;
        const LogCapture log;
        CHECK(f.hand.setParent(f.root));
        CHECK(f.root.children() == Entities{ f.arm, f.leg, f.hand });
        CHECK(f.hand.setParent({}));
        CHECK_FALSE(f.hand.parent());
        CHECK(f.leg.setParent(f.null));
        CHECK_FALSE(f.leg.parent());
        CHECK(f.leg.setParent({})); // A root already
        CHECK(log.warnings.empty());
    }

    TEST_CASE("setParent warns once and changes nothing where the registry refuses")
    {
        Fixture f;
        const LogCapture log;
        for (int call = 0; call < 10; ++call)
        {
            CHECK_FALSE(f.root.setParent(f.hand));
            CHECK_FALSE(f.leg.setParent(f.gone));
            CHECK_FALSE(f.arm.setParent(f.arm));
            CHECK_FALSE(f.gone.setParent(f.root));
            CHECK_FALSE(f.null.setParent(f.root));
            CHECK_FALSE(Entity{}.setParent(f.root));
        }
        CHECK(log.warnings.size() == 6);
        CHECK(log.mentions("Cannot set the parent: the parent is the entity or one of its descendants (entity 'Root')"));
        CHECK(log.mentions("Cannot set the parent: an entity is null or destroyed (entity 'Leg')"));
        CHECK(f.root.subtree() == Entities{ f.root, f.arm, f.hand, f.leg });
    }

    TEST_CASE("setHidden hides and shows the entity itself, once however often it is called")
    {
        Fixture f;
        const LogCapture log;
        CHECK_FALSE(f.arm.hidden());
        f.arm.setHidden(false);
        CHECK_FALSE(f.arm.hidden());
        f.arm.setHidden(true);
        f.arm.setHidden(true);
        CHECK(f.arm.hidden());
        CHECK(f.arm.has<aegis::Hidden>());
        CHECK_FALSE(f.root.hidden());
        CHECK_FALSE(f.hand.hidden()); // Below it, so not drawn either, but it was not set itself
        f.arm.setHidden(!f.arm.hidden());
        CHECK_FALSE(f.arm.hidden());
        CHECK_FALSE(f.arm.has<aegis::Hidden>());
        CHECK(log.warnings.empty());
    }

    TEST_CASE("setHidden warns once about an entity that is null or gone, which is not hidden")
    {
        Fixture f;
        const LogCapture log;
        for (int call = 0; call < 10; ++call)
        {
            for (const auto nobody : f.nobodies())
            {
                nobody.setHidden(true);
                nobody.setHidden(false);
                CHECK_FALSE(nobody.hidden());
            }
        }
        CHECK(log.warnings.size() == 3);
        CHECK(log.mentions("Cannot hide or show: the entity is null or gone"));
    }

    TEST_CASE("destroy takes it and what is below it at the start of the next update")
    {
        Fixture f;
        f.arm.destroy();
        for (const auto nobody : f.nobodies())
            nobody.destroy();
        CHECK(f.arm);
        f.world.update(0.016f);
        CHECK_FALSE(f.arm);
        CHECK_FALSE(f.hand);
        CHECK(f.root.subtree() == Entities{ f.root, f.leg });
    }

    TEST_CASE("destroy warns in a registry without a World")
    {
        Registry registry;
        const Entity entity{ registry, registry.create("Crate") };
        const LogCapture log;
        entity.destroy();
        CHECK(entity);
        CHECK(log.mentions("the registry belongs to no world"));
    }

    TEST_CASE("two are equal when world and ID are, and every null one equals every other")
    {
        Fixture f;
        Fixture other;
        CHECK(f.root == Entity{ f.world.registry(), f.root.id() });
        CHECK(f.root != f.arm);
        REQUIRE(f.root.id() == other.root.id()); // Both worlds count their entities alike
        CHECK(f.root != other.root);
        CHECK(f.null == other.null);
        CHECK(f.null == Entity{});
        CHECK(f.root != f.null);
        CHECK(f.gone != f.null);
    }

    TEST_CASE("it compares with a bare ID on either side")
    {
        Fixture f;
        const auto id = f.root.id();
        CHECK(f.root == id);
        CHECK(id == f.root);
        CHECK(f.arm != id);
        CHECK(id != f.arm);
        CHECK(Entity{} == aegis::world::Entity{});
        CHECK(aegis::world::Entity{} == f.null);
    }

    TEST_CASE("it is a key of a hash table")
    {
        Fixture f;
        Fixture other;
        std::unordered_set<Entity> set{ f.root, f.arm, f.root, other.root, f.null, other.null, Entity{} };
        CHECK(set.size() == 4);
        CHECK(set.contains(Entity{ f.world.registry(), f.root.id() }));
        CHECK_FALSE(set.contains(f.leg));
    }
}

TEST_SUITE("world::warnOnce")
{
    TEST_CASE("ten calls log one line that names the entity, and one more after a reset")
    {
        Fixture f;
        const LogCapture log;
        const auto warnAll = [&f] {
            for (int call = 0; call < 10; ++call)
            {
                f.root.warnOnce("Cannot jump: it has no body");
                aegis::world::warnOnce(f.world.registry(), f.root, "Cannot jump: it has no body"); // The same memory
                f.gone.warnOnce("Cannot jump: it has no body");
                f.null.warnOnce("Cannot jump: it has no body");
                aegis::world::warnOnce(f.world.registry(), {}, "Cannot jump: it has no body");
            }
        };
        warnAll();
        CHECK(log.warnings == std::vector<std::string>{
                                  "Cannot jump: it has no body (entity 'Root')",
                                  "Cannot jump: it has no body (an entity that is gone)",
                                  "Cannot jump: it has no body",
                              });

        f.world.reset();
        f.root = f.create("Root");
        warnAll();
        CHECK(log.warnings.size() == 6);
        CHECK(log.count("(entity 'Root')") == 2);
        CHECK(log.count("(an entity that is gone)") == 2);
    }

    TEST_CASE("another entity, another message and another world log their own line")
    {
        Fixture f;
        Fixture other;
        const LogCapture log;
        f.root.warnOnce("first");
        f.arm.warnOnce("first");
        f.root.warnOnce("second");
        other.root.warnOnce("first");
        other.null.warnOnce("first");
        f.null.warnOnce("first");
        CHECK(log.warnings.size() == 6);
    }

    TEST_CASE("an Entity of no world logs its message once per run")
    {
        Fixture f;
        const LogCapture log;
        for (int call = 0; call < 10; ++call)
        {
            Entity{}.warnOnce("nobody can jump");
            f.world.reset();
        }
        CHECK(log.warnings == std::vector<std::string>{ "nobody can jump" });
    }

    TEST_CASE("the log subject is the entity")
    {
        Fixture f;
        std::vector<aegis::log::Subject> subjects;
        aegis::log::setSink([&](const aegis::log::Message& message) { subjects.push_back(message.subject); });
        f.root.warnOnce("about the root");
        f.null.warnOnce("about the world");
        aegis::log::setSink({});
        REQUIRE(subjects.size() == 2);
        CHECK(subjects[0] == aegis::log::Subject::entity(f.root.get<aegis::StableId>().value));
        CHECK_FALSE(subjects[1]);
    }
}
