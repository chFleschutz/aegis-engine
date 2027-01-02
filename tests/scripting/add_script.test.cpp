#include <doctest/doctest.h>

import std;
import aegis.reflect;
import aegis.scripting;
import aegis.world;
import test_support;

// Entity::addScript: what a script does to give an entity another script while the world plays.
namespace
{
using namespace aegis;
using namespace aegis::scripting;
using aegis::reflect::TypeRegistry;
using aegis::world::World;
using test_support::LogCapture;

enum class Hook
{
    Create,
    FixedUpdate,
    Update,
};

// Counts its hooks, and keeps its field as its onCreate found it
struct Counter : Script
{
    float speed{ 1.0f };
    std::optional<float> createdSpeed;
    int creates{ 0 };
    int fixedUpdates{ 0 };
    int updates{ 0 };

    void onCreate() override
    {
        createdSpeed = speed;
        ++creates;
    }
    void onFixedUpdate(float) override { ++fixedUpdates; }
    void onUpdate(float) override { ++updates; }

    auto counts() const -> std::array<int, 3> { return { creates, fixedUpdates, updates }; }
};

// Another, to be told from those that were there before
struct Added : Counter
{
};

// Adds 'count' Added to 'target' the first time 'when' runs, and sets their field after the call
struct Adder : Counter
{
    Hook when{ Hook::Update };
    aegis::Entity target;
    int count{ 1 };
    bool done{ false };

    void onCreate() override
    {
        Counter::onCreate();
        addIn(Hook::Create);
    }
    void onFixedUpdate(float stepSeconds) override
    {
        Counter::onFixedUpdate(stepSeconds);
        addIn(Hook::FixedUpdate);
    }
    void onUpdate(float deltaSeconds) override
    {
        Counter::onUpdate(deltaSeconds);
        addIn(Hook::Update);
    }

private:
    void addIn(Hook now)
    {
        if (now != when || done)
            return;
        done = true;
        for (int i = 0; i < count; ++i)
        {
            auto* added = target.addScript<Added>();
            REQUIRE(added);
            CHECK(added->creates == 0); // Not before the hook is over
            added->speed = 7.0f;
        }
    }
};

// Tries to add a script to its entity when it ends
struct LateAdder : Script
{
    static inline int refused{ 0 };

    void onDestroy() override
    {
        const auto scripts = entity().get<Scripts>().entries.size();
        refused += entity().addScript<Added>() ? 0 : 1;
        refused += entity().addScript<Added>() ? 0 : 1;
        CHECK(entity().get<Scripts>().entries.size() == scripts);
    }
};

struct Fuel
{
    float liters{ 1.0f };
};

// Needs a component that is registered
struct Motor : Counter
{
    static void describe(auto& type) { type.template needs<Fuel>(); }
};

struct Ghost
{
};

// Needs one that isn't
struct Haunted : Script
{
    static void describe(auto& type) { type.template needs<Ghost>(); }
};

struct Unregistered : Script
{
};

// A script whose Script base is not at the start of the object
struct Mixin
{
    int padding{ 3 };
    virtual ~Mixin() = default;
};

struct Mixed : Mixin, Script
{
};

struct Fixture
{
    Fixture()
    {
        REQUIRE(world::registerComponent<Fuel>(types, "Fuel"));
        REQUIRE(registerScript<Counter>(types, "Counter"));
        REQUIRE(registerScript<Added>(types, "Added"));
        REQUIRE(registerScript<Adder>(types, "Adder"));
        REQUIRE(registerScript<LateAdder>(types, "LateAdder"));
        REQUIRE(registerScript<Motor>(types, "Motor"));
        REQUIRE(registerScript<Haunted>(types, "Haunted"));
        REQUIRE(registerScript<Mixed>(types, "Mixed"));
        scene.registry().setContext<const TypeRegistry>(types);
        scene.addSystem<ScriptSystem>();
        scene.fixedStep().setStep(0.25f);
    }

    auto create(std::string name = "Crate") -> aegis::Entity
    {
        return aegis::Entity{ scene.registry(), scene.registry().create(name) };
    }

    TypeRegistry types;
    World scene;
};

auto scriptCount(aegis::Entity entity) -> std::size_t
{
    const auto* scripts = entity.tryGet<Scripts>();
    return scripts ? scripts->entries.size() : 0;
}
}

TEST_SUITE("Entity::addScript")
{
    TEST_CASE("a script added to its own entity starts in the same round, once, with the fields set after the call")
    {
        Fixture f;
        const auto entity = f.create();
        auto* adder = entity.addScript<Adder>();
        REQUIRE(adder);
        adder->target = entity;
        std::array<int, 3> expected{};
        SUBCASE("in onCreate")
        {
            adder->when = Hook::Create;
            expected = { 1, 2, 2 };
        }
        SUBCASE("in onFixedUpdate")
        {
            adder->when = Hook::FixedUpdate;
            expected = { 1, 2, 2 };
        }
        SUBCASE("in onUpdate")
        {
            adder->when = Hook::Update;
            expected = { 1, 1, 2 };
        }
        f.scene.begin();
        f.scene.update(0.25f);
        f.scene.update(0.25f);

        const auto* added = entity.script<Added>();
        REQUIRE(added);
        CHECK(added->counts() == expected);
        CHECK(added->createdSpeed == 7.0f);
        CHECK(scriptCount(entity) == 2);
    }

    TEST_CASE("a script added to another entity starts in the next round at the latest, once, with the fields set after the call")
    {
        Fixture f;
        const auto first = f.create("First");
        const auto entity = f.create("Adder");
        const auto last = f.create("Last");
        aegis::Entity target;
        SUBCASE("to one without scripts")
        {
            target = f.create("Bare");
        }
        // One of these two has had its turn when the Adder's comes, whichever way the system goes through the entities
        SUBCASE("to one before it")
        {
            REQUIRE(first.addScript<Counter>());
            target = first;
        }
        SUBCASE("to one after it")
        {
            target = last;
        }
        auto* adder = entity.addScript<Adder>();
        REQUIRE(adder);
        adder->target = target;
        if (target == last)
            REQUIRE(last.addScript<Counter>());
        f.scene.begin();
        f.scene.update(0.1f); // No fixed step: it is added in this onUpdate

        const auto* added = target.script<Added>();
        REQUIRE(added);
        const int already = added->creates; // 1 where the entity's turn was still to come
        CHECK(added->updates == already);
        f.scene.update(0.1f);
        f.scene.update(0.1f);
        CHECK(added->creates == 1);
        CHECK(added->updates == already + 2);
        CHECK(added->createdSpeed == 7.0f);
    }

    TEST_CASE("adding scripts in a hook leaves every other script its hooks")
    {
        // What the hooks of each script were called in a world whose Adders add 'count' scripts to 'bare' entities and to
        // their own
        const auto play = [](Hook when, int count) {
            Fixture f;
            std::vector<const Counter*> neighbours;
            const auto addNeighbours = [&](aegis::Entity entity) {
                for (int i = 0; i < 3; ++i)
                    neighbours.push_back(entity.addScript<Counter>());
            };
            for (int i = 0; i < 4; ++i)
            {
                const auto entity = f.create();
                addNeighbours(entity);
                for (const auto target : { entity, f.create("Bare") })
                {
                    auto* adder = entity.addScript<Adder>();
                    REQUIRE(adder);
                    adder->when = when;
                    adder->target = target;
                    adder->count = count;
                    neighbours.push_back(adder);
                }
                addNeighbours(entity);
            }
            f.scene.begin();
            for (int i = 0; i < 3; ++i)
                f.scene.update(0.5f);
            std::vector<std::array<int, 3>> counts;
            for (const auto* neighbour : neighbours)
                counts.push_back(neighbour->counts());
            return counts;
        };

        for (const auto when : { Hook::Create, Hook::FixedUpdate, Hook::Update })
        {
            CAPTURE(static_cast<int>(when));
            const auto counts = play(when, 40); // Enough to move the entries and the components
            CHECK(counts == play(when, 0));
            CHECK(counts == std::vector(32, std::array{ 1, 6, 3 }));
        }
    }

    TEST_CASE("adds a second script of a type after the first")
    {
        Fixture f;
        const auto entity = f.create();
        auto* first = entity.addScript<Counter>();
        auto* second = entity.addScript<Counter>();
        REQUIRE(second);
        CHECK(first != second);
        CHECK(entity.script<Counter>() == first);
        CHECK(scriptCount(entity) == 2);
    }

    TEST_CASE("gives a script whose Script base is not at the start of the object")
    {
        Fixture f;
        const auto* script = f.create().addScript<Mixed>();
        REQUIRE(script);
        CHECK(script->padding == 3);
    }

    TEST_CASE("a script waits for a component it needs, with one warning, and the component isn't added")
    {
        Fixture f;
        LogCapture capture;
        const auto entity = f.create();
        const auto* motor = entity.addScript<Motor>();
        REQUIRE(motor);
        CHECK(capture.warnings.empty());
        f.scene.begin();
        f.scene.update(0.25f);
        f.scene.update(0.25f);
        CHECK(motor->counts() == std::array{ 0, 0, 0 });
        CHECK_FALSE(entity.has<Fuel>());
        CHECK(capture.warnings.size() == 1);
        CHECK(capture.mentions("Motor on 'Crate' doesn't run: the entity has no Fuel"));

        entity.add<Fuel>();
        f.scene.update(0.25f);
        CHECK(motor->counts() == std::array{ 1, 1, 1 });
    }

    TEST_CASE("warns once and gives null for a script it can't make, and changes nothing")
    {
        Fixture f;
        LogCapture capture;
        const auto entity = f.create();
        SUBCASE("of a type that isn't registered")
        {
            CHECK(entity.addScript<Unregistered>() == nullptr);
            CHECK(entity.addScript<Unregistered>() == nullptr);
            CHECK(capture.mentions("Unregistered"));
            CHECK(capture.mentions("its type is not registered (entity 'Crate')"));
        }
        SUBCASE("that needs a component that isn't registered")
        {
            CHECK(entity.addScript<Haunted>() == nullptr);
            CHECK(entity.addScript<Haunted>() == nullptr);
            CHECK(capture.mentions("Cannot add the script Haunted: "));
            CHECK(capture.mentions("Ghost"));
        }
        SUBCASE("in a world without a type registry")
        {
            f.scene.registry().eraseContext<const TypeRegistry>();
            CHECK(entity.addScript<Added>() == nullptr);
            CHECK(f.create("Another").addScript<Added>() == nullptr);
            CHECK(capture.mentions("Cannot add a script: the world has no type registry"));
        }
        CHECK(capture.warnings.size() == 1);
        CHECK_FALSE(entity.has<Scripts>());
    }

    TEST_CASE("warns once and gives null for an entity that is null or gone")
    {
        Fixture f;
        LogCapture capture;
        aegis::Entity entity;
        SUBCASE("of no world") {}
        SUBCASE("null")
        {
            entity = aegis::Entity{ f.scene.registry(), {} };
        }
        SUBCASE("destroyed")
        {
            entity = f.create();
            f.scene.registry().destroy(entity);
        }
        const auto entities = f.scene.registry().entityCount();
        CHECK(entity.addScript<Added>() == nullptr);
        CHECK(entity.addScript<Added>() == nullptr);
        CHECK(capture.warnings.size() == 1);
        CHECK(capture.mentions("Cannot add a script: the entity is null or gone"));
        CHECK(f.scene.registry().entityCount() == entities);
    }

    TEST_CASE("warns once and gives null for an entity whose onDestroy is running")
    {
        Fixture f;
        const auto entity = f.create();
        REQUIRE(entity.addScript<LateAdder>());
        f.scene.begin();
        LateAdder::refused = 0;
        LogCapture capture;
        SUBCASE("as it is destroyed")
        {
            entity.destroy();
            f.scene.update(0.1f);
        }
        SUBCASE("as the world is reset")
        {
            f.scene.reset();
        }
        CHECK(LateAdder::refused == 2);
        CHECK(capture.warnings.size() == 1);
        CHECK(capture.mentions("Cannot add a script: the entity is being destroyed (entity 'Crate')"));
    }
}
