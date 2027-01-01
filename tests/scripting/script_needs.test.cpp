#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.reflect;
import aegis.world;
import aegis.scripting;
import test_support;

// Scripts that name the components they can't run without (reflect::TypeBuilder::needs).
namespace
{
using namespace aegis;
using namespace aegis::scripting;
using aegis::reflect::TypeRegistry;
using aegis::world::World;
using test_support::LogCapture;

struct Health
{
    float value{ 100.0f };
};

struct Armor
{
    float value{ 1.0f };
};

// What the Regenerators did, in order. Each hook uses the Health without a check.
std::vector<std::string> g_log;

struct Regenerator : Script
{
    bool dropsHealth{ false }; // In onCreate

    static void describe(auto& type) { type.template needs<Health>(); }

    void onCreate() override
    {
        entity().get<Health>().value = 1.0f;
        g_log.push_back("create");
        if (dropsHealth)
            entity().remove<Health>();
    }
    void onFixedUpdate(float) override
    {
        entity().get<Health>().value += 1.0f;
        g_log.push_back("fixed");
    }
    void onUpdate(float) override
    {
        entity().get<Health>().value += 1.0f;
        g_log.push_back("update");
    }
    void onDestroy() override
    {
        entity().get<Health>().value = 0.0f;
        g_log.push_back("destroy");
    }
};

// Runs beside a script that waits
struct Free : Script
{
    void onUpdate(float) override { g_log.push_back("free"); }
};

struct Tank : Script
{
    static void describe(auto& type) { type.template needs<Health, Armor>(); }
};

struct Fixture
{
    Fixture()
    {
        g_log.clear();
        REQUIRE(world::registerComponent<Health>(types, "Health"));
        REQUIRE(world::registerComponent<Armor>(types, "Armor"));
        REQUIRE(registerScript<Regenerator>(types, "Regenerator"));
        REQUIRE(registerScript<Free>(types, "Free"));
        REQUIRE(registerScript<Tank>(types, "Tank"));
        REQUIRE(types.validate());
        scene.addSystem<ScriptSystem>();
        scene.fixedStep().setStep(0.25f);
    }

    auto attach(std::string_view script, std::string_view name = "Crate") -> aegis::Entity
    {
        const aegis::Entity entity{ scene.registry(), scene.registry().create(std::string{ name }) };
        REQUIRE(attachScript(scene.registry(), types, entity, script));
        return entity;
    }

    // An update without a fixed step
    void update() { scene.update(0.001f); }

    // What the scripts did since the last call
    auto log() -> std::vector<std::string> { return std::exchange(g_log, {}); }

    TypeRegistry types;
    World scene;
};

using Log = std::vector<std::string>;
}

TEST_SUITE("scripting::needs")
{
    TEST_CASE("a script without its component doesn't run, and warns once over ten updates")
    {
        Fixture f;
        LogCapture capture;
        const auto entity = f.attach("Regenerator");
        f.scene.begin();
        for (int i = 0; i < 10; ++i)
            f.scene.update(0.25f); // With a fixed step each
        CHECK(f.log().empty());
        REQUIRE(capture.warnings.size() == 1);
        CHECK(capture.mentions("Regenerator"));
        CHECK(capture.mentions("'Crate'"));
        CHECK(capture.mentions("Health"));

        entity.destroy();
        CHECK(f.log().empty()); // It never ran, so it has no onDestroy
        CHECK(capture.warnings.size() == 1);
    }

    TEST_CASE("a script with its component runs without a warning")
    {
        Fixture f;
        LogCapture capture;
        f.attach("Regenerator").add<Health>();
        f.scene.begin();
        CHECK(f.log() == Log{ "create" });
        f.scene.update(0.25f);
        CHECK(f.log() == Log{ "fixed", "update" });
        f.scene.reset();
        CHECK(f.log() == Log{ "destroy" });
        CHECK(capture.warnings.empty());
    }

    TEST_CASE("it starts with onCreate once the component is there")
    {
        Fixture f;
        LogCapture capture;
        const auto entity = f.attach("Regenerator");
        f.update();
        CHECK(f.log().empty());

        entity.add<Health>();
        f.scene.update(0.25f);
        CHECK(f.log() == Log{ "create", "fixed", "update" });
    }

    TEST_CASE("its hooks stop while the component is gone, and go on without another onCreate")
    {
        Fixture f;
        LogCapture capture;
        const auto entity = f.attach("Regenerator");
        entity.add<Health>();
        f.update();
        CHECK(f.log() == Log{ "create", "update" });

        entity.remove<Health>();
        f.scene.update(0.25f);
        f.scene.update(0.25f);
        CHECK(f.log().empty());
        CHECK(capture.warnings.size() == 1);

        entity.add<Health>();
        f.update();
        CHECK(f.log() == Log{ "update" });

        entity.remove<Health>();
        f.update();
        CHECK(f.log().empty());
        CHECK(capture.warnings.size() == 1); // Once in the script's life
    }

    TEST_CASE("onDestroy isn't called without the component")
    {
        Fixture f;
        LogCapture capture;
        const auto lacking = f.attach("Regenerator");
        lacking.add<Health>();
        const auto whole = f.attach("Regenerator");
        whole.add<Health>();
        f.update();
        f.log();

        lacking.remove<Health>();
        lacking.destroy();
        whole.destroy();
        f.update();
        CHECK(f.log() == Log{ "destroy" });
    }

    TEST_CASE("an onCreate that removes the component stops the hooks after it")
    {
        Fixture f;
        LogCapture capture;
        const auto entity = f.attach("Regenerator");
        entity.add<Health>();
        entity.script<Regenerator>()->dropsHealth = true;
        f.update();
        CHECK(f.log() == Log{ "create" });
    }

    TEST_CASE("the entity's other scripts run meanwhile")
    {
        Fixture f;
        LogCapture capture;
        const auto entity = f.attach("Regenerator");
        REQUIRE(attachScript(f.scene.registry(), f.types, entity, "Free"));
        f.update();
        CHECK(f.log() == Log{ "free" });
    }

    TEST_CASE("warns once per missing component and script")
    {
        Fixture f;
        LogCapture capture;
        const auto tank = f.attach("Tank", "Tiger");
        f.attach("Tank", "Leopard").add<Armor>();
        f.update();
        f.update();
        CHECK(capture.warnings.size() == 3);
        CHECK(capture.count("'Tiger'") == 2);
        CHECK(capture.count("'Leopard'") == 1);

        tank.add<Health>();
        f.update();
        CHECK(capture.warnings.size() == 3);
    }

    TEST_CASE("the warning is about the entity")
    {
        Fixture f;
        std::vector<log::Subject> subjects;
        const auto entity = f.attach("Regenerator");
        log::setSink([&subjects](const log::Message& message) { subjects.push_back(message.subject); });
        f.update();
        log::setSink({});
        CHECK(subjects == std::vector{ log::Subject::entity(entity.get<StableId>().value) });
    }

    TEST_CASE("attachScript refuses a needed component that is not registered with a storage")
    {
        TypeRegistry types; // Nobody validates it
        World scene;
        REQUIRE(registerScript<Regenerator>(types, "Regenerator"));
        const auto entity = scene.registry().create();
        const auto unregistered = attachScript(scene.registry(), types, entity, "Regenerator");
        REQUIRE_FALSE(unregistered);
        CHECK(unregistered.error().code == reflect::ErrorCode::UnknownType);

        REQUIRE(types.component<Health>("Health")); // Without a ComponentStorage
        const auto stored = attachScript(scene.registry(), types, entity, "Regenerator");
        REQUIRE_FALSE(stored);
        CHECK(stored.error().code == reflect::ErrorCode::UnknownType);
        CHECK(types.validate().error().code == reflect::ErrorCode::UnknownType);
        CHECK_FALSE(scene.registry().has<Scripts>(entity)); // Nothing attached
    }
}
