#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.platform;
import aegis.reflect;
import aegis.world;
import aegis.scripting;
import test_support;

namespace
{
using namespace aegis;
using namespace aegis::scripting;
using aegis::reflect::TypeRegistry;
using aegis::world::World;

// What the test scripts did, in order: "<tag>.<hook>".
std::vector<std::string> g_log;

// Writes its hooks to g_log. `tag` is a registered field, so each instance can be told apart.
struct Recorder : Script
{
    std::string tag{ "rec" };

    void onCreate(ScriptContext&) override { g_log.push_back(tag + ".create"); }
    void onUpdate(ScriptContext&, float) override { g_log.push_back(tag + ".update"); }
    void onDestroy(ScriptContext& context) override
    {
        // "!" marks an entity that already lost its components
        const bool intact = context.has<Transform, Name>() && context.registry().valid(context.entity());
        g_log.push_back(tag + ".destroy" + (intact ? "" : "!"));
    }
};

// Writes its creation, fixed steps and updates to g_log
struct Stepper : Script
{
    void onCreate(ScriptContext&) override { g_log.push_back("step.create"); }
    void onFixedUpdate(ScriptContext& context, float step) override
    {
        CHECK(step == context.registry().time().fixedStepSeconds);
        g_log.push_back("step.fixed");
    }
    void onUpdate(ScriptContext&, float) override { g_log.push_back("step.update"); }
};

// Moves its entity every update, by a registered speed
struct Mover : Script
{
    float speed{ 1.0f };
    void onUpdate(ScriptContext& context, float deltaSeconds) override
    {
        context.get<Transform>().location.x += speed * deltaSeconds;
    }
};

// Destroys its own entity in the first update
struct Suicide : Script
{
    void onUpdate(ScriptContext& context, float) override
    {
        g_log.push_back("suicide.update");
        context.registry().destroyKeepingChildren(context.entity());
        g_log.push_back("suicide.after");
    }
    void onDestroy(ScriptContext&) override { g_log.push_back("suicide.destroy"); }
};

// Destroys its entity's parent, and so its own entity, when it ends
struct ParentDestroyer : Script
{
    void onDestroy(ScriptContext& context) override
    {
        g_log.push_back("parentDestroyer.destroy");
        if (const auto parent = context.registry().parent(context.entity()))
            context.registry().destroy(parent);
    }
};

// Spawns an entity with a Recorder in the first update
struct EntitySpawner : Script
{
    const TypeRegistry* types{ nullptr };
    bool spawned{ false };
    void onUpdate(ScriptContext& context, float) override
    {
        if (spawned)
            return;
        spawned = true;
        const auto child = context.registry().create("Spawned");
        CHECK(attachScript(context.registry(), *types, child, "Recorder"));
    }
};

// Logs each hook, to see what its messages are about
struct Talker : Script
{
    void onCreate(ScriptContext&) override { log::info("talk.create"); }
    void onFixedUpdate(ScriptContext&, float) override { log::info("talk.fixed"); }
    void onUpdate(ScriptContext&, float) override { log::info("talk.update"); }
    void onDestroy(ScriptContext&) override { log::info("talk.destroy"); }
};

// The log messages of its lifetime with their subjects, instead of stderr
struct SubjectCapture
{
    SubjectCapture()
    {
        log::setSink([this](const log::Message& message) { messages.emplace_back(std::string{ message.text }, message.subject); });
    }
    ~SubjectCapture() { log::setSink({}); }
    SubjectCapture(const SubjectCapture&) = delete;
    auto operator=(const SubjectCapture&) -> SubjectCapture& = delete;

    std::vector<std::pair<std::string, log::Subject>> messages;
};

// Counts the presses of the action Jump that its hooks see, and the steps it is down in
struct PressCounter : Script
{
    int fixedPresses{ 0 };
    int fixedReleases{ 0 };
    int fixedDown{ 0 };
    int fixedSteps{ 0 };
    int updatePresses{ 0 };

    void onFixedUpdate(ScriptContext& context, float) override
    {
        const auto jump = context.input().action("Jump");
        fixedPresses += jump.pressed() ? 1 : 0;
        fixedReleases += jump.released() ? 1 : 0;
        fixedDown += jump.down() ? 1 : 0;
        ++fixedSteps;
    }
    void onUpdate(ScriptContext& context, float) override { updatePresses += context.input().action("Jump").pressed() ? 1 : 0; }
};

struct Orphan : Script
{
};

struct NoDefault : Script
{
    explicit NoDefault(int) {}
};

// A script whose Script base is not at the start of the object
struct Mixin
{
    int padding[3]{ 1, 2, 3 };
    virtual ~Mixin() = default;
};

struct MultiBase : Mixin, Script
{
    void onUpdate(ScriptContext&, float) override { g_log.push_back("multi.update"); }
};

// A Mover with a brake, to be found as either
struct BrakingMover : Mover
{
    void brake() { speed = 0.0f; }
};

struct Fixture
{
    Fixture()
    {
        g_log.clear();
        REQUIRE(registerScript<Recorder>(types, "Recorder")->field("tag", &Recorder::tag).status());
        REQUIRE(registerScript<Mover>(types, "Mover")->field("speed", &Mover::speed).status());
        REQUIRE(registerScript<BrakingMover>(types, "BrakingMover"));
        REQUIRE(registerScript<Stepper>(types, "Stepper"));
        REQUIRE(registerScript<Suicide>(types, "Suicide"));
        REQUIRE(registerScript<ParentDestroyer>(types, "ParentDestroyer"));
        REQUIRE(registerScript<EntitySpawner>(types, "EntitySpawner"));
        REQUIRE(registerScript<NoDefault>(types, "NoDefault"));
        REQUIRE(registerScript<MultiBase>(types, "MultiBase"));
        REQUIRE(registerScript<Talker>(types, "Talker"));
        REQUIRE(types.script<Orphan>("Orphan"));
        REQUIRE(types.component<Transform>("Transform"));
        scene.addSystem<ScriptSystem>();
    }

    auto spawn(std::string_view script, const std::string& name = "Entity") -> world::Entity
    {
        const auto entity = scene.registry().create(name);
        REQUIRE(attachScript(scene.registry(), types, entity, script));
        return entity;
    }

    auto spawnRecorder(const std::string& tag) -> world::Entity
    {
        const auto entity = scene.registry().create(tag);
        auto script = attachScript(scene.registry(), types, entity, "Recorder");
        REQUIRE(script);
        static_cast<Recorder*>(*script)->tag = tag;
        return entity;
    }

    TypeRegistry types;
    World scene;
};
}

namespace
{
// A PressCounter in a world with steps of 0.25 s, driven by an InputState with Space as the action Jump
struct StepInputFixture
{
    StepInputFixture()
    {
        platform::InputMap map;
        REQUIRE(map.addAction("Jump", { platform::Key::Space }));
        input.setMap(std::move(map));
        REQUIRE(registerScript<PressCounter>(types, "PressCounter"));
        scene.addSystem<ScriptSystem>(input);
        scene.fixedStep().setStep(0.25f);
        auto script = attachScript(scene.registry(), types, scene.registry().create("Counter"), "PressCounter");
        REQUIRE(script);
        counter = static_cast<PressCounter*>(*script);
        scene.begin();
    }

    // One frame in which Space goes through 'actions', with 'captured' keys
    void frame(float deltaSeconds, std::initializer_list<platform::KeyAction> actions = {}, std::span<const platform::Key> captured = {})
    {
        input.beginFrame();
        for (const auto action : actions)
            input.apply(platform::KeyEvent{ platform::Key::Space, action, platform::Modifiers::None });
        input.setCaptured(false, false, captured);
        scene.update(deltaSeconds);
    }

    platform::InputState input;
    TypeRegistry types;
    World scene;
    PressCounter* counter{ nullptr };
};
}

TEST_SUITE("Entity::script")
{
    TEST_CASE("finds a script by its type and by a base of it")
    {
        Fixture f;
        const aegis::Entity entity{ f.scene.registry(), f.spawn("Recorder") };
        CHECK(entity.script<Recorder>() == entity.get<Scripts>().entries[0].script.get());
        CHECK(entity.script<Mover>() == nullptr);

        REQUIRE(attachScript(f.scene.registry(), f.types, entity, "BrakingMover"));
        auto* mover = entity.script<Mover>();
        REQUIRE(mover);
        auto* braking = entity.script<BrakingMover>();
        CHECK(braking == mover);
        braking->brake();
        CHECK(mover->speed == 0.0f);
        CHECK(entity.script<Script>() == entity.script<Recorder>());
    }

    TEST_CASE("gives the first attached of two scripts of one type, and a base type isn't the derived one")
    {
        Fixture f;
        const aegis::Entity entity{ f.scene.registry(), f.spawn("Mover") };
        REQUIRE(attachScript(f.scene.registry(), f.types, entity, "Mover"));
        CHECK(entity.script<Mover>() == entity.get<Scripts>().entries[0].script.get());
        CHECK(entity.script<BrakingMover>() == nullptr);
    }

    TEST_CASE("finds a script whose Script base is not at the start of the object")
    {
        Fixture f;
        const aegis::Entity entity{ f.scene.registry(), f.spawn("MultiBase") };
        const auto* script = entity.script<MultiBase>();
        REQUIRE(script);
        CHECK(script->padding[2] == 3);
    }

    TEST_CASE("is null for an entity without scripts, a dead one and a null one")
    {
        Fixture f;
        auto& registry = f.scene.registry();
        CHECK(aegis::Entity{ registry, registry.create() }.script<Mover>() == nullptr);
        const aegis::Entity gone{ registry, f.spawn("Mover") };
        registry.destroy(gone);
        CHECK(gone.script<Mover>() == nullptr);
        CHECK(aegis::Entity{ registry, {} }.script<Mover>() == nullptr);
        CHECK(aegis::Entity{}.script<Mover>() == nullptr);
    }
}

TEST_SUITE("scripting::attachScript")
{
    TEST_CASE("creates the script registered under the name")
    {
        Fixture f;
        const auto entity = f.scene.registry().create();
        const auto script = attachScript(f.scene.registry(), f.types, entity, "Recorder");
        REQUIRE(script);
        CHECK(dynamic_cast<Recorder*>(*script));
        REQUIRE(f.scene.registry().has<Scripts>(entity));
        const auto& entries = f.scene.registry().get<Scripts>(entity).entries;
        REQUIRE(entries.size() == 1);
        CHECK(entries[0].name == "Recorder");
        CHECK(entries[0].script.get() == *script);
    }

    TEST_CASE("attaches several scripts to one entity in order")
    {
        Fixture f;
        const auto entity = f.spawn("Recorder");
        REQUIRE(attachScript(f.scene.registry(), f.types, entity, "Mover"));
        const auto& entries = f.scene.registry().get<Scripts>(entity).entries;
        REQUIRE(entries.size() == 2);
        CHECK(entries[0].name == "Recorder");
        CHECK(entries[1].name == "Mover");
    }

    TEST_CASE("reports an unknown script name")
    {
        Fixture f;
        const auto entity = f.scene.registry().create();
        const auto script = attachScript(f.scene.registry(), f.types, entity, "Nope");
        REQUIRE_FALSE(script);
        CHECK(script.error().code == reflect::ErrorCode::UnknownType);
        CHECK(script.error().message.contains("Nope"));
        CHECK_FALSE(f.scene.registry().has<Scripts>(entity)); // Nothing attached
    }

    TEST_CASE("reports a name that is a component, not a script")
    {
        Fixture f;
        const auto entity = f.scene.registry().create();
        const auto script = attachScript(f.scene.registry(), f.types, entity, "Transform");
        REQUIRE_FALSE(script);
        CHECK(script.error().code == reflect::ErrorCode::WrongCategory);
    }

    TEST_CASE("reports a script that cannot be created by name")
    {
        Fixture f;
        const auto entity = f.scene.registry().create();
        const auto script = attachScript(f.scene.registry(), f.types, entity, "NoDefault");
        REQUIRE_FALSE(script);
        CHECK(script.error().code == reflect::ErrorCode::NotConstructible);
    }

    TEST_CASE("attaches a script whose Script base is not its first base")
    {
        Fixture f;
        const auto entity = f.spawn("MultiBase");
        f.scene.begin();
        f.scene.update(0.016f);
        CHECK(g_log == std::vector<std::string>{ "multi.update" });
        f.scene.registry().destroyKeepingChildren(entity); // Destroys through the right pointer
    }

    TEST_CASE("refuses a script registered without its Script base")
    {
        Fixture f;
        const auto entity = f.scene.registry().create();
        const auto script = attachScript(f.scene.registry(), f.types, entity, "Orphan");
        REQUIRE_FALSE(script);
        CHECK(script.error().code == reflect::ErrorCode::WrongCategory);
        CHECK_FALSE(f.scene.registry().has<Scripts>(entity));
    }

    TEST_CASE("sets a script's registered fields before it runs")
    {
        Fixture f;
        const auto entity = f.spawn("Mover");
        auto* mover = dynamic_cast<Mover*>(f.scene.registry().get<Scripts>(entity).entries[0].script.get());
        REQUIRE(mover);
        CHECK(f.types.find("Mover")->setText(mover, "speed", "4"));

        f.scene.begin();
        f.scene.update(0.5f);
        CHECK(f.scene.registry().get<Transform>(entity).location.x == doctest::Approx(2.0f));
    }
}

TEST_SUITE("scripting::ScriptSystem")
{
    TEST_CASE("calls onCreate once at begin, then onUpdate every frame")
    {
        Fixture f;
        f.spawnRecorder("a");
        f.scene.begin();
        CHECK(g_log == std::vector<std::string>{ "a.create" });
        f.scene.update(0.016f);
        f.scene.update(0.016f);
        CHECK(g_log == std::vector<std::string>{ "a.create", "a.update", "a.update" });
    }

    TEST_CASE("creates a script before its first update when it starts after begin")
    {
        Fixture f;
        f.scene.begin();
        f.spawnRecorder("late");
        CHECK(g_log.empty());
        f.scene.update(0.016f);
        f.scene.update(0.016f);
        CHECK(g_log == std::vector<std::string>{ "late.create", "late.update", "late.update" });
    }

    TEST_CASE("calls onFixedUpdate once per fixed step, after onCreate and before onUpdate")
    {
        Fixture f;
        f.scene.fixedStep().setStep(0.25f);
        f.spawn("Stepper");
        f.scene.update(0.5f);
        CHECK(g_log == std::vector<std::string>{ "step.create", "step.fixed", "step.fixed", "step.update" });
        g_log.clear();
        f.scene.update(0.125f);
        CHECK(g_log == std::vector<std::string>{ "step.update" });
    }

    TEST_CASE("a press in a frame without a fixed step reaches the next frame's first step alone")
    {
        using enum platform::KeyAction;
        StepInputFixture f;
        f.frame(0.125f, { Press });
        CHECK(f.counter->fixedSteps == 0);
        CHECK(f.counter->updatePresses == 1); // In its frame

        f.frame(0.625f);
        CHECK(f.counter->fixedSteps == 3);
        CHECK(f.counter->fixedPresses == 1);
        CHECK(f.counter->updatePresses == 1);

        f.frame(0.25f);
        CHECK(f.counter->fixedPresses == 1);
    }

    TEST_CASE("a press in a frame with two fixed steps reaches one of them, and a held key is down in each")
    {
        using enum platform::KeyAction;
        StepInputFixture f;
        f.frame(0.5f, { Press });
        CHECK(f.counter->fixedSteps == 2);
        CHECK(f.counter->fixedPresses == 1);
        CHECK(f.counter->fixedDown == 2);
        CHECK(f.counter->updatePresses == 1);

        f.frame(0.5f);
        CHECK(f.counter->fixedPresses == 1);
        CHECK(f.counter->fixedDown == 4);
        CHECK(f.counter->fixedReleases == 0);

        f.frame(0.5f, { Release });
        CHECK(f.counter->fixedDown == 4);
        CHECK(f.counter->fixedReleases == 1);
    }

    TEST_CASE("a key tapped between two fixed steps reaches the next step as pressed and released")
    {
        using enum platform::KeyAction;
        StepInputFixture f;
        f.frame(0.0625f, { Press });
        f.frame(0.0625f, { Release });
        f.frame(0.125f);
        CHECK(f.counter->fixedSteps == 1);
        CHECK(f.counter->fixedPresses == 1);
        CHECK(f.counter->fixedReleases == 1);
        CHECK(f.counter->fixedDown == 0);
    }

    TEST_CASE("a press while the time scale is 0 reaches no fixed step")
    {
        using enum platform::KeyAction;
        StepInputFixture f;
        f.frame(0.25f);
        f.scene.setTimeScale(0.0f);
        f.frame(0.25f, { Press });
        f.frame(0.25f);
        CHECK(f.counter->updatePresses == 1); // The frame's input still shows it, for a menu
        f.scene.setTimeScale(1.0f);
        f.frame(0.25f);
        CHECK(f.counter->fixedSteps == 2);
        CHECK(f.counter->fixedPresses == 0);
        CHECK(f.counter->fixedDown == 1); // Still held

        f.frame(0.25f, { Release });
        f.frame(0.25f, { Press });
        CHECK(f.counter->fixedPresses == 1);
    }

    TEST_CASE("a press in the first frame after a pause counts, when the key was held into it and released")
    {
        using enum platform::KeyAction;
        StepInputFixture f;
        f.frame(0.25f, { Press });
        f.scene.setTimeScale(0.0f);
        f.frame(0.25f, { Release });
        f.scene.setTimeScale(1.0f);
        f.frame(0.25f, { Press });
        CHECK(f.counter->fixedPresses == 2);
    }

    TEST_CASE("a captured key's press reaches no fixed step, also once the capture ends")
    {
        using enum platform::KeyAction;
        StepInputFixture f;
        const std::array captured{ platform::Key::Space };
        f.frame(0.125f, { Press }, captured);
        f.frame(0.125f);
        CHECK(f.counter->fixedSteps == 1);
        CHECK(f.counter->fixedPresses == 0);
        CHECK(f.counter->fixedDown == 1);
    }

    TEST_CASE("what a script logs in any hook is about its entity")
    {
        Fixture f;
        f.scene.fixedStep().setStep(0.25f);
        const auto first = f.spawn("Talker");
        const auto second = f.spawn("Talker");
        const auto firstSubject = log::Subject::entity(f.scene.registry().get<StableId>(first).value);
        const auto secondSubject = log::Subject::entity(f.scene.registry().get<StableId>(second).value);

        SubjectCapture capture;
        f.scene.update(0.25f);
        f.scene.registry().destroyKeepingChildren(second);
        log::info("outside");

        // The view's order of the two entities is entt's, so look each message up by its subject
        const auto hooksOf = [&](const log::Subject& subject) {
            std::vector<std::string> hooks;
            for (const auto& [text, of] : capture.messages)
            {
                if (of == subject)
                    hooks.push_back(text);
            }
            return hooks;
        };
        CHECK(hooksOf(firstSubject) == std::vector<std::string>{ "talk.create", "talk.fixed", "talk.update" });
        CHECK(hooksOf(secondSubject) == std::vector<std::string>{ "talk.create", "talk.fixed", "talk.update", "talk.destroy" });
        REQUIRE_FALSE(capture.messages.empty());
        CHECK(capture.messages.back() == std::pair<std::string, log::Subject>{ "outside", log::Subject{} });
        CHECK_FALSE(log::currentSubject());
    }

    TEST_CASE("runs onCreate, then the frame's fixed steps, then onUpdate, for any number of fixed steps")
    {
        Fixture f;
        f.scene.fixedStep().setStep(0.25f);
        f.spawn("Stepper");

        float delta = 0.0f;
        std::vector<std::string> expected{ "step.create" };
        SUBCASE("no fixed step")
        {
            delta = 0.125f;
        }
        SUBCASE("one fixed step")
        {
            delta = 0.25f;
            expected.push_back("step.fixed");
        }
        SUBCASE("three fixed steps")
        {
            delta = 0.75f;
            expected.insert(expected.end(), 3, "step.fixed");
        }
        expected.push_back("step.update");

        f.scene.update(delta);
        CHECK(g_log == expected);
    }

    TEST_CASE("creates a script added mid-play once, before its first fixed step")
    {
        Fixture f;
        f.scene.fixedStep().setStep(0.25f);
        f.scene.begin();
        f.scene.update(0.25f);

        f.spawn("Stepper");
        f.scene.update(0.5f);
        f.scene.update(0.25f);
        CHECK(g_log == std::vector<std::string>{ "step.create", "step.fixed", "step.fixed", "step.update", "step.fixed", "step.update" });
    }

    TEST_CASE("runs the scripts of an entity in attach order")
    {
        Fixture f;
        const auto entity = f.spawnRecorder("first");
        auto second = attachScript(f.scene.registry(), f.types, entity, "Recorder");
        REQUIRE(second);
        static_cast<Recorder*>(*second)->tag = "second";

        f.scene.begin();
        f.scene.update(0.016f);
        CHECK(g_log == std::vector<std::string>{ "first.create", "second.create", "first.update", "second.update" });
        g_log.clear();
        f.scene.registry().destroyKeepingChildren(entity);
        CHECK(g_log == std::vector<std::string>{ "first.destroy", "second.destroy" });
    }

    TEST_CASE("calls onDestroy when the entity is destroyed, while it still has its components")
    {
        Fixture f;
        const auto entity = f.spawnRecorder("a");
        f.scene.begin();
        g_log.clear();

        f.scene.registry().destroyKeepingChildren(entity);
        CHECK(g_log == std::vector<std::string>{ "a.destroy" }); // No "!": Transform and Name were still there
        f.scene.update(0.016f);
        CHECK(g_log == std::vector<std::string>{ "a.destroy" }); // Not updated any more
    }

    TEST_CASE("does not call onDestroy for a script that was never created")
    {
        Fixture f;
        const auto entity = f.spawnRecorder("a");
        f.scene.registry().destroyKeepingChildren(entity);
        CHECK(g_log.empty());
    }

    TEST_CASE("does not call onDestroy on reset for a script that was never created")
    {
        Fixture f;
        f.scene.begin();
        f.spawnRecorder("late"); // Attached after begin, never updated
        f.scene.reset();
        CHECK(g_log.empty());
        CHECK(f.scene.registry().entityCount() == 0);
    }

    TEST_CASE("calls onDestroy for every script on reset, then removes the entities")
    {
        Fixture f;
        f.spawnRecorder("a");
        f.spawnRecorder("b");
        f.scene.registry().create("No scripts");
        f.scene.begin();
        g_log.clear();

        f.scene.reset();
        CHECK(g_log.size() == 2);
        CHECK(std::ranges::count(g_log, "a.destroy") == 1); // With the entity intact
        CHECK(std::ranges::count(g_log, "b.destroy") == 1);
        CHECK(f.scene.registry().entityCount() == 0);
    }

    TEST_CASE("a script can destroy its entity's parent when it ends")
    {
        Fixture f;
        auto& registry = f.scene.registry();
        const auto parent = f.spawnRecorder("parent");
        const auto child = f.spawn("ParentDestroyer");
        REQUIRE(registry.setParent(child, parent));
        f.scene.begin();
        f.scene.update(0.016f);
        g_log.clear();

        SUBCASE("on reset")
        {
            f.scene.reset();
        }
        SUBCASE("with its entity")
        {
            registry.destroy(child);
        }
        CHECK(std::ranges::count(g_log, "parentDestroyer.destroy") == 1);
        CHECK(std::ranges::count(g_log, "parent.destroy") == 1);
        CHECK(g_log.size() == 2);
        CHECK(registry.entityCount() == 0);
    }

    TEST_CASE("does not end a script twice")
    {
        Fixture f;
        f.spawnRecorder("a");
        f.scene.begin();
        g_log.clear();

        f.scene.reset();
        f.scene.reset();
        CHECK(g_log == std::vector<std::string>{ "a.destroy" });
    }

    TEST_CASE("calls onDestroy when the scene is destroyed")
    {
        Fixture f;
        {
            World scene;
            scene.addSystem<ScriptSystem>();
            const auto entity = scene.registry().create("a");
            auto script = attachScript(scene.registry(), f.types, entity, "Recorder");
            REQUIRE(script);
            static_cast<Recorder*>(*script)->tag = "scoped";
            scene.begin();
            g_log.clear();
        }
        CHECK(g_log == std::vector<std::string>{ "scoped.destroy" });
    }

    TEST_CASE("a reset scene can be filled and run again")
    {
        Fixture f;
        f.spawnRecorder("old");
        f.scene.begin();
        f.scene.reset();
        g_log.clear();

        f.scene.addSystem<ScriptSystem>();
        const auto entity = f.spawnRecorder("new");
        f.scene.begin();
        f.scene.update(0.016f);
        f.scene.registry().destroyKeepingChildren(entity); // Only the new system's destroy listener is left
        CHECK(g_log == std::vector<std::string>{ "new.create", "new.update", "new.destroy" });
    }

    TEST_CASE("a script can destroy its own entity during its update")
    {
        Fixture f;
        const auto entity = f.spawn("Suicide");
        f.scene.begin();
        f.scene.update(0.016f);
        CHECK(g_log == std::vector<std::string>{ "suicide.update", "suicide.destroy", "suicide.after" });
        CHECK_FALSE(f.scene.registry().valid(entity));
        f.scene.update(0.016f); // Nothing left to run
        CHECK(g_log.size() == 3);
    }

    TEST_CASE("a script can spawn an entity with a script")
    {
        Fixture f;
        const auto spawner = f.spawn("EntitySpawner");
        auto* script = dynamic_cast<EntitySpawner*>(f.scene.registry().get<Scripts>(spawner).entries[0].script.get());
        REQUIRE(script);
        script->types = &f.types;

        f.scene.begin();
        f.scene.update(0.016f); // Spawns
        f.scene.update(0.016f); // The new script starts
        CHECK(g_log == std::vector<std::string>{ "rec.create", "rec.update" });
    }

    TEST_CASE("gives scripts their entity and its components")
    {
        Fixture f;
        const auto a = f.spawn("Mover", "A");
        const auto b = f.spawn("Mover", "B");
        f.scene.registry().get<Transform>(b).location.x = 10.0f;
        f.scene.begin();
        f.scene.update(1.0f);
        CHECK(f.scene.registry().get<Transform>(a).location.x == doctest::Approx(1.0f));
        CHECK(f.scene.registry().get<Transform>(b).location.x == doctest::Approx(11.0f));
    }

    TEST_CASE("ends the scripts when the system goes away")
    {
        g_log.clear();
        TypeRegistry types;
        REQUIRE(registerScript<Recorder>(types, "Recorder"));
        World scene;
        scene.addSystem<ScriptSystem>();
        const auto entity = scene.registry().create();
        REQUIRE(attachScript(scene.registry(), types, entity, "Recorder"));
        scene.begin();
        scene.reset();
        CHECK(g_log == std::vector<std::string>{ "rec.create", "rec.destroy" });
        CHECK(scene.registry().entityCount() == 0);
    }
}

TEST_SUITE("scripting::ScriptSystem in edit mode")
{
    TEST_CASE("an edit world neither creates nor updates scripts")
    {
        Fixture f;
        f.spawnRecorder("a");
        f.scene.begin(world::UpdateMode::Edit);
        f.scene.update(0.016f, world::UpdateMode::Edit);
        CHECK(g_log.empty());
    }

    TEST_CASE("an edit world runs no fixed steps of scripts")
    {
        Fixture f;
        f.spawn("Stepper");
        f.scene.update(1.0f, world::UpdateMode::Edit);
        CHECK(g_log.empty());
    }

    TEST_CASE("an edit world does not move an entity with a moving script")
    {
        Fixture f;
        const auto entity = f.spawn("Mover");
        f.scene.update(1.0f, world::UpdateMode::Edit);
        CHECK(f.scene.registry().get<Transform>(entity).location.x == doctest::Approx(0.0f));
    }
}

namespace
{
struct Ping
{
    std::uint64_t from{ 0 };
};

// Reads the world's time in its update
struct Clock : Script
{
    std::vector<std::uint64_t> frames;
    void onUpdate(ScriptContext& context, float deltaSeconds) override
    {
        CHECK(context.time().deltaSeconds == deltaSeconds);
        frames.push_back(context.time().frame);
    }
};

// Emits a Ping with its entity's ID in every update and records the senders of the Pings it read
struct Pinger : Script
{
    std::vector<std::vector<std::uint64_t>> received;
    void onUpdate(ScriptContext& context, float) override
    {
        std::vector<std::uint64_t> senders;
        for (const auto& ping : context.events<Ping>())
            senders.push_back(ping.from);
        received.push_back(std::move(senders));
        context.emit(Ping{ context.get<StableId>().value });
    }
};

struct Numbered
{
    int value{ 0 };
};

// Emits a Numbered in each of its first `emits` updates, 0 first, and records those its hooks read
struct NumberedReader : Script
{
    int emits{ 0 };
    int emitted{ 0 };
    std::vector<int> created;
    std::vector<int> fixed;
    std::vector<int> updated;

    void onCreate(ScriptContext& context) override { read(context, created); }
    void onFixedUpdate(ScriptContext& context, float) override { read(context, fixed); }
    void onUpdate(ScriptContext& context, float) override
    {
        read(context, updated);
        if (emitted < emits)
            context.emit(Numbered{ emitted++ });
    }

private:
    static void read(const ScriptContext& context, std::vector<int>& values)
    {
        for (const auto& event : context.events<Numbered>())
            values.push_back(event.value);
    }
};

// Emits the Numbered after each one a fixed step reads, up to `last`, while it reads them
struct NumberedCounter : Script
{
    int last{ 0 };
    std::vector<int> fixed;

    void onFixedUpdate(ScriptContext& context, float) override
    {
        for (const auto& event : context.events<Numbered>())
        {
            for (int value = event.value + 1; value <= last; ++value)
                context.emit(Numbered{ value });
            fixed.push_back(event.value);
        }
        last = 0;
    }
};

// Destroys the entity with the StableId `target` (and its children) in its first update
struct Destroyer : Script
{
    std::uint64_t target{ 0 };
    bool alive{ false }; // Whether the target was still there right after the call
    void onUpdate(ScriptContext& context, float) override
    {
        if (target == 0)
            return;
        const auto entity = context.find(StableId{ target });
        REQUIRE(entity);
        context.destroy(entity);
        alive = context.registry().valid(entity);
        target = 0;
    }
};

// Tries to spawn in its first update; a world without a Spawner refuses
struct LonelySpawner : Script
{
    std::optional<world::Entity> result;
    void onUpdate(ScriptContext& context, float) override
    {
        if (!result)
            result = context.spawn(assets::AssetId{ 42 });
    }
};

// Pauses the world in its first update, and records the deltas and scales each update gives it
struct Pauser : Script
{
    struct Frame
    {
        float delta;
        float unscaled;
        float scale;
    };
    std::vector<Frame> frames;
    int fixedSteps{ 0 };

    void onFixedUpdate(ScriptContext&, float) override { ++fixedSteps; }
    void onUpdate(ScriptContext& context, float deltaSeconds) override
    {
        CHECK(context.time().deltaSeconds == deltaSeconds);
        frames.push_back({ deltaSeconds, context.time().unscaledDeltaSeconds, context.time().timeScale });
        if (frames.size() == 1)
            context.setTimeScale(0.0f);
    }
};

template<typename T>
auto scriptOf(world::Registry& registry, world::Entity entity) -> T*
{
    return dynamic_cast<T*>(registry.get<Scripts>(entity).entries[0].script.get());
}

// The one scene a PropSpawner knows: an entity with a Prop
constexpr assets::AssetId propScene{ 42 };

// Keeps what it finds in onCreate: its field and its entity's Transform, as whoever spawned it set them up
struct Prop : Script
{
    float speed{ 1.0f };
    std::optional<float> createdSpeed;
    math::Float3 createdAt;

    void onCreate(ScriptContext& context) override
    {
        createdSpeed = speed;
        createdAt = context.get<Transform>().location;
    }
};

class PropSpawner final : public Spawner
{
public:
    explicit PropSpawner(const TypeRegistry& types) :
        m_types{ types }
    {
    }

    auto spawn(World& world, assets::AssetId scene, world::Entity parent) -> std::expected<world::Entity, std::string> override
    {
        if (scene != propScene)
            return std::unexpected{ std::string{ "not the prop's scene" } };
        auto& registry = world.registry();
        const auto holder = registry.create("Prop");
        REQUIRE(attachScript(registry, m_types, holder, "Prop"));
        if (parent)
            REQUIRE(registry.addChild(parent, holder));
        ++spawned;
        return holder;
    }

    int spawned{ 0 };

private:
    const TypeRegistry& m_types;
};

// Spawns a prop once, in the hook `when`, and sets it up there
struct PropThrower : Script
{
    enum class When
    {
        Create,
        FixedUpdate,
        Update,
        Destroy,
    };
    When when{ When::Update };
    world::Entity parent;
    world::Entity prop;

    void onCreate(ScriptContext& context) override { spawnIn(When::Create, context); }
    void onFixedUpdate(ScriptContext& context, float) override { spawnIn(When::FixedUpdate, context); }
    void onUpdate(ScriptContext& context, float) override { spawnIn(When::Update, context); }
    void onDestroy(ScriptContext& context) override { spawnIn(When::Destroy, context); }

private:
    void spawnIn(When now, ScriptContext& context)
    {
        if (now != when || prop)
            return;
        prop = context.spawn(propScene, parent, Transform{ .location = { 1.0f, 2.0f, 3.0f } });
        REQUIRE(context.registry().valid(prop));
        CHECK(context.registry().get<Transform>(prop).location == math::Float3{ 1.0f, 2.0f, 3.0f });
        context.registry().get<Transform>(prop).location.x = 5.0f;
        scriptOf<Prop>(context.registry(), prop)->speed = 7.0f;
    }
};

struct ContextFixture : Fixture
{
    ContextFixture()
    {
        REQUIRE(registerScript<Clock>(types, "Clock"));
        REQUIRE(registerScript<Pinger>(types, "Pinger"));
        REQUIRE(registerScript<Destroyer>(types, "Destroyer"));
        REQUIRE(registerScript<LonelySpawner>(types, "LonelySpawner"));
        REQUIRE(registerScript<Pauser>(types, "Pauser"));
        REQUIRE(registerScript<NumberedReader>(types, "NumberedReader"));
        REQUIRE(registerScript<NumberedCounter>(types, "NumberedCounter"));
    }
};

// A world that can spawn props, with a PropThrower
struct SpawnFixture : ContextFixture
{
    SpawnFixture()
    {
        REQUIRE(registerScript<Prop>(types, "Prop"));
        REQUIRE(registerScript<PropThrower>(types, "PropThrower"));
        scene.registry().setContext<Spawner>(spawner);
        scene.fixedStep().setStep(0.25f);
        thrower = spawn("PropThrower");
    }
    ~SpawnFixture() { scene.reset(); } // Its scripts may spawn as it ends, through the spawner, which goes first
    SpawnFixture(const SpawnFixture&) = delete;
    auto operator=(const SpawnFixture&) -> SpawnFixture& = delete;

    auto script() -> PropThrower& { return *scriptOf<PropThrower>(scene.registry(), thrower); }

    PropSpawner spawner{ types };
    world::Entity thrower;
};
}

TEST_SUITE("scripting::ScriptContext")
{
    TEST_CASE("gives the world's time")
    {
        ContextFixture f;
        const auto entity = f.spawn("Clock");
        f.scene.update(0.25f);
        f.scene.update(0.5f);
        CHECK(scriptOf<Clock>(f.scene.registry(), entity)->frames == std::vector<std::uint64_t>{ 1, 2 });
    }

    TEST_CASE("a script's setTimeScale applies from the next update, and the script keeps running")
    {
        ContextFixture f;
        const auto entity = f.spawn("Pauser");
        f.scene.fixedStep().setStep(0.25f);
        f.scene.update(0.25f); // Pauses
        CHECK(f.scene.timeScale() == 0.0f);
        f.scene.update(0.5f);
        f.scene.update(0.5f);

        const auto* script = scriptOf<Pauser>(f.scene.registry(), entity);
        REQUIRE(script->frames.size() == 3);
        CHECK(script->frames[0].delta == 0.25f);
        CHECK(script->frames[0].scale == 1.0f);
        for (std::size_t frame = 1; frame < 3; ++frame)
        {
            CHECK(script->frames[frame].delta == 0.0f);
            CHECK(script->frames[frame].unscaled == 0.5f);
            CHECK(script->frames[frame].scale == 0.0f);
        }
        CHECK(script->fixedSteps == 1); // Only the first update's
    }

    TEST_CASE("setTimeScale does nothing in a registry without a world")
    {
        world::Registry registry;
        const auto entity = registry.create("Lonely");
        const ScriptContext context{ registry, entity, platform::InputState{} };
        context.setTimeScale(0.0f); // Warns
        CHECK(registry.time().timeScale == 1.0f);
    }

    TEST_CASE("scripts read in the next update the events other scripts emitted, whatever their order")
    {
        ContextFixture f;
        const auto a = f.spawn("Pinger", "A");
        const auto b = f.spawn("Pinger", "B");
        const auto idA = f.scene.registry().get<StableId>(a).value;
        const auto idB = f.scene.registry().get<StableId>(b).value;

        f.scene.update(0.016f);
        f.scene.update(0.016f);

        // Both read both pings, in the order the scripts ran (the entities' order in the view)
        const auto& receivedA = scriptOf<Pinger>(f.scene.registry(), a)->received;
        const auto& receivedB = scriptOf<Pinger>(f.scene.registry(), b)->received;
        CHECK(receivedA == receivedB);
        REQUIRE(receivedA.size() == 2);
        CHECK(receivedA[0].empty());
        auto senders = receivedA[1];
        std::ranges::sort(senders);
        auto expected = std::vector<std::uint64_t>{ idA, idB };
        std::ranges::sort(expected);
        CHECK(senders == expected);
    }

    TEST_CASE("fixed steps and updates each read every event once, whatever the frame rate")
    {
        for (const float framesPerSecond : { 30.0f, 60.0f, 144.0f })
        {
            CAPTURE(framesPerSecond);
            ContextFixture f;
            const auto entity = f.spawn("NumberedReader");
            auto* script = scriptOf<NumberedReader>(f.scene.registry(), entity);
            script->emits = 100;
            for (int frame = 0; frame < 110; ++frame) // The last ones only read
                f.scene.update(1.0f / framesPerSecond);

            const auto expected = std::views::iota(0, 100) | std::ranges::to<std::vector>();
            CHECK(script->fixed == expected);
            CHECK(script->updated == expected);
        }
    }

    TEST_CASE("an event emitted just before a pause reaches one fixed step after it, and those emitted during it none")
    {
        // Paused by a time scale of 0, or by an editor, which updates the world in UpdateMode::Edit
        for (const auto mode : { world::UpdateMode::Play, world::UpdateMode::Edit })
        {
            CAPTURE(static_cast<int>(mode));
            ContextFixture f;
            f.scene.fixedStep().setStep(0.25f);
            const auto entity = f.spawn("NumberedReader");
            auto* script = scriptOf<NumberedReader>(f.scene.registry(), entity);
            script->emits = 1;
            f.scene.update(0.25f); // Emits 0

            if (mode == world::UpdateMode::Play)
                f.scene.setTimeScale(0.0f);
            for (int frame = 1; frame <= 100; ++frame)
            {
                f.scene.update(0.25f, mode);
                f.scene.registry().events().emit(Numbered{ frame });
            }
            CHECK(script->fixed.empty());

            f.scene.setTimeScale(1.0f);
            f.scene.update(0.5f); // Two steps
            f.scene.update(0.25f);
            CHECK(script->fixed == std::vector<int>{ 0 });
            CHECK(script->updated.back() == 100); // onUpdate reads what the pause's last frame emitted
        }
    }

    TEST_CASE("a script emits the event type it reads in a fixed step, and reads those in the next update's steps")
    {
        ContextFixture f;
        f.scene.fixedStep().setStep(0.25f);
        const auto entity = f.spawn("NumberedCounter");
        auto* script = scriptOf<NumberedCounter>(f.scene.registry(), entity);
        script->last = 50; // Enough for the queue to grow while it is read
        f.scene.registry().events().emit(Numbered{ 0 });
        f.scene.registry().events().emit(Numbered{ 50 });

        f.scene.update(0.5f); // Two steps: the second reads neither of the two again, nor what the first emitted
        CHECK(script->fixed == std::vector<int>{ 0, 50 });
        f.scene.update(0.25f);
        std::vector<int> expected{ 0, 50 };
        std::ranges::copy(std::views::iota(1, 51), std::back_inserter(expected));
        CHECK(script->fixed == expected);
    }

    TEST_CASE("an onCreate just before a script's first fixed step reads the frame's events, as onUpdate does")
    {
        ContextFixture f;
        f.scene.fixedStep().setStep(0.25f);
        f.scene.registry().events().emit(Numbered{ 0 });
        f.scene.update(0.125f); // Runs no step, so 0 waits for one
        f.scene.registry().events().emit(Numbered{ 1 });
        const auto entity = f.spawn("NumberedReader");
        f.scene.update(0.125f);
        const auto* script = scriptOf<NumberedReader>(f.scene.registry(), entity);
        CHECK(script->created == std::vector<int>{ 1 });
        CHECK(script->fixed == std::vector<int>{ 0, 1 });
        CHECK(script->updated == std::vector<int>{ 1 });
    }

    TEST_CASE("finds an entity by its StableId, and a null one for an unknown ID")
    {
        ContextFixture f;
        const auto entity = f.scene.registry().create("Target");
        const ScriptContext context{ f.scene.registry(), entity, platform::InputState{} };
        CHECK(context.find(f.scene.registry().get<StableId>(entity)) == entity);
        const auto unknown = context.find(StableId{ f.scene.registry().unusedId() });
        CHECK_FALSE(unknown);
        CHECK(&unknown.registry() == &f.scene.registry());
        CHECK(&context.find(EntityRef{}).registry() == &f.scene.registry());
    }

    TEST_CASE("destroy removes the entity and its children at the start of the next update, with onDestroy")
    {
        ContextFixture f;
        const auto target = f.spawnRecorder("target");
        const auto child = f.spawnRecorder("child");
        REQUIRE(f.scene.registry().setParent(child, target));
        const auto destroyer = f.spawn("Destroyer");
        auto* script = scriptOf<Destroyer>(f.scene.registry(), destroyer);
        script->target = f.scene.registry().get<StableId>(target).value;

        f.scene.update(0.016f); // Asks
        CHECK(script->alive);   // Deferred
        CHECK(f.scene.registry().valid(target));
        CHECK(f.scene.registry().valid(child));

        g_log.clear();
        f.scene.update(0.016f); // Destroys, before any script runs
        CHECK_FALSE(f.scene.registry().valid(target));
        CHECK_FALSE(f.scene.registry().valid(child));
        CHECK(g_log == std::vector<std::string>{ "child.destroy", "target.destroy" });
    }

    TEST_CASE("destroying an entity that is gone by the next update does nothing")
    {
        ContextFixture f;
        const auto target = f.scene.registry().create("Target");
        const ScriptContext context{ f.scene.registry(), target, platform::InputState{} };
        context.destroy(target);
        f.scene.registry().destroyKeepingChildren(target);
        const auto other = f.scene.registry().create("Other"); // May reuse the slot
        f.scene.update(0.016f);
        CHECK(f.scene.registry().valid(other));
    }

    TEST_CASE("spawn returns a null entity in a world without a Spawner")
    {
        ContextFixture f;
        const auto entity = f.spawn("LonelySpawner");
        const auto before = f.scene.registry().entityCount();
        f.scene.update(0.016f);
        f.scene.update(0.016f);
        const auto* script = scriptOf<LonelySpawner>(f.scene.registry(), entity);
        REQUIRE(script->result);
        CHECK_FALSE(*script->result);
        CHECK(f.scene.registry().entityCount() == before);
    }

    TEST_CASE("spawn returns the entity at once, and what the hook then sets on it is there in its script's onCreate")
    {
        SpawnFixture f;
        auto& registry = f.scene.registry();
        const auto prop = [&] { return scriptOf<Prop>(registry, f.script().prop); };

        SUBCASE("in onCreate")
        {
            f.script().when = PropThrower::When::Create;
            f.scene.begin();
            REQUIRE(f.script().prop);
            CHECK_FALSE(prop()->createdSpeed); // Not in the run of the scripts that spawned it
            f.scene.update(0.0f);
        }
        SUBCASE("in onFixedUpdate, whose props start in the same update")
        {
            f.script().when = PropThrower::When::FixedUpdate;
            f.scene.update(0.25f);
        }
        SUBCASE("in onUpdate")
        {
            f.script().when = PropThrower::When::Update;
            f.scene.update(0.0f);
            REQUIRE(f.script().prop);
            CHECK_FALSE(prop()->createdSpeed);
            f.scene.update(0.0f);
        }

        REQUIRE(f.script().prop);
        CHECK(f.spawner.spawned == 1);
        CHECK_FALSE(registry.parent(f.script().prop));
        REQUIRE(prop()->createdSpeed);
        CHECK(*prop()->createdSpeed == 7.0f);
        CHECK(prop()->createdAt == math::Float3{ 5.0f, 2.0f, 3.0f });
    }

    TEST_CASE("spawn makes the entity a child of the parent it is given")
    {
        SpawnFixture f;
        f.script().parent = f.thrower;
        f.scene.update(0.0f);
        REQUIRE(f.script().prop);
        CHECK(f.scene.registry().parent(f.script().prop) == f.thrower);
    }

    TEST_CASE("what an onDestroy spawns below its dying entity stays, as a root entity")
    {
        SpawnFixture f;
        auto& registry = f.scene.registry();
        auto& script = f.script();
        script.when = PropThrower::When::Destroy;
        script.parent = f.thrower;
        const auto kept = registry.get<Scripts>(f.thrower).entries[0].script; // Outlives its entity
        f.scene.update(0.0f);

        registry.destroy(f.thrower);
        CHECK_FALSE(registry.valid(f.thrower));
        REQUIRE(registry.valid(script.prop));
        CHECK_FALSE(registry.parent(script.prop));
        f.scene.update(0.0f);
        CHECK(scriptOf<Prop>(registry, script.prop)->createdSpeed == 7.0f);
    }

    TEST_CASE("what an onDestroy spawns while the world is reset goes with the rest")
    {
        SpawnFixture f;
        f.script().when = PropThrower::When::Destroy;
        f.scene.update(0.0f);
        f.scene.reset();
        CHECK(f.spawner.spawned == 1);
        CHECK(f.scene.registry().entityCount() == 0);
    }

    TEST_CASE("spawn below an entity that is gone, or of a scene that doesn't load, returns a null entity and logs why")
    {
        SpawnFixture f;
        auto& registry = f.scene.registry();
        const platform::InputState input;
        const ScriptContext context{ registry, f.thrower, input };
        const auto gone = registry.create("Gone");
        registry.destroy(gone);
        const auto before = registry.entityCount();

        const test_support::LogCapture log;
        const auto none = context.spawn(propScene, gone);
        CHECK_FALSE(none);
        CHECK(&none.registry() == &registry);
        CHECK(log.mentions("its parent is not alive"));
        CHECK_FALSE(context.spawn(assets::AssetId{ 43 }));
        CHECK(log.mentions("not the prop's scene"));
        CHECK(log.warnings.size() == 2);
        CHECK(f.spawner.spawned == 0);
        CHECK(registry.entityCount() == before);
    }

    TEST_CASE("a reference to a component stays valid while others are spawned")
    {
        SpawnFixture f;
        auto& registry = f.scene.registry();
        const platform::InputState input;
        const ScriptContext context{ registry, f.thrower, input };
        const auto& transform = context.get<Transform>();
        const auto& scripts = context.get<Scripts>();
        for (int i = 0; i < 3000; ++i) // More than a page of entt's storage holds (1024)
            REQUIRE(context.spawn(propScene));
        CHECK(&transform == &context.get<Transform>());
        CHECK(&scripts == &context.get<Scripts>());
    }
}
