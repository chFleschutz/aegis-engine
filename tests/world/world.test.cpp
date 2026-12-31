#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.world;

namespace
{
using aegis::world::Entity;
using aegis::world::Registry;
using aegis::world::System;
using aegis::world::World;

// Logs its lifecycle hooks, with whether the registry it got still has entities
class Lifecycle : public System
{
public:
    Lifecycle(std::vector<std::string>& log, const Registry& expected) :
        m_log(log),
        m_expected(expected)
    {
    }

    void onAttach(Registry& registry) override { log("attach", registry); }
    void onDetach(Registry& registry) override { log("detach", registry); }

private:
    void log(const std::string& hook, Registry& registry)
    {
        CHECK(&registry == &m_expected);
        m_log.push_back(hook + (registry.view<aegis::Name>().empty() ? "" : "+entities"));
    }

    std::vector<std::string>& m_log;
    const Registry& m_expected;
};

// Records whether the registry has it as its context in onAttach and onDetach
class Probe : public System
{
public:
    Probe(bool& atAttach, bool& atDetach) :
        m_atAttach(atAttach),
        m_atDetach(atDetach)
    {
    }

    void onAttach(Registry& registry) override { m_atAttach = registry.context<Probe>() == this; }
    void onDetach(Registry& registry) override { m_atDetach = registry.context<Probe>() == this; }

private:
    bool& m_atAttach;
    bool& m_atDetach;
};

// Records whether a Probe is still the registry's context in its onDetach
class Watcher : public System
{
public:
    explicit Watcher(bool& seen) :
        m_seen(seen)
    {
    }
    void onDetach(Registry& registry) override { m_seen = registry.context<Probe>() != nullptr; }

private:
    bool& m_seen;
};

// A system that runs in UpdateMode::Edit or not, by its parameter
template<bool Edit>
class Starter : public System
{
public:
    [[nodiscard]] auto runsInEdit() const -> bool override { return Edit; }
};

// Counts the snapshots; the tag makes distinct types, one per system a world holds
template<int Tag>
class Counter : public System
{
public:
    explicit Counter(int& count) :
        m_count(count)
    {
    }
    void onSnapshot(Registry&) override { ++m_count; }

private:
    int& m_count;
};
}

TEST_SUITE("world::World")
{
    TEST_CASE("a scene without slot entities has null slots")
    {
        World scene;
        CHECK(scene.mainCamera() == Entity{});
        CHECK(scene.ambientLight() == Entity{});
        CHECK(scene.directionalLight() == Entity{});
    }

    TEST_CASE("slots are the entities that carry the slot components")
    {
        World scene;
        auto& registry = scene.registry();
        const auto camera = registry.create("Main Camera");
        registry.add<aegis::MainCamera>(camera);
        const auto ambient = registry.create("Ambient Light");
        registry.add<aegis::AmbientLight>(ambient);
        const auto directional = registry.create("Directional Light");
        registry.add<aegis::DirectionalLight>(directional);

        CHECK(scene.mainCamera() == camera);
        CHECK(scene.ambientLight() == ambient);
        CHECK(scene.directionalLight() == directional);
    }

    TEST_CASE("slot entities read as null once they are destroyed")
    {
        World scene;
        auto& registry = scene.registry();
        const auto camera = registry.create("Main Camera");
        const auto ambient = registry.create("Ambient Light");
        const auto directional = registry.create("Directional Light");
        scene.setMainCamera(camera);
        registry.add<aegis::AmbientLight>(ambient);
        registry.add<aegis::DirectionalLight>(directional);
        CHECK(scene.mainCamera() == camera);

        registry.destroyKeepingChildren(camera);
        registry.destroyKeepingChildren(ambient);
        registry.destroyKeepingChildren(directional);

        CHECK(scene.mainCamera() == Entity{});
        CHECK(scene.ambientLight() == Entity{});
        CHECK(scene.directionalLight() == Entity{});
    }

    TEST_CASE("a slot stays null when its destroyed entity's id is recycled")
    {
        World scene;
        auto& registry = scene.registry();
        const auto camera = registry.create();
        scene.setMainCamera(camera);
        registry.destroyKeepingChildren(camera);

        registry.create(); // Takes the freed id with a new version
        CHECK(scene.mainCamera() == Entity{});
    }

    TEST_CASE("a slot reads as null once the entity loses the slot component")
    {
        World scene;
        auto& registry = scene.registry();
        const auto ambient = registry.create();
        registry.add<aegis::AmbientLight>(ambient);
        registry.remove<aegis::AmbientLight>(ambient);
        CHECK(scene.ambientLight() == Entity{});
    }

    TEST_CASE("setMainCamera moves the tag to the new camera")
    {
        World scene;
        auto& registry = scene.registry();
        const auto first = registry.create("First");
        const auto second = registry.create("Second");
        scene.setMainCamera(first);
        scene.setMainCamera(second);

        CHECK(scene.mainCamera() == second);
        CHECK_FALSE(registry.has<aegis::MainCamera>(first));
        scene.setMainCamera(second); // Again: still one tag
        CHECK(scene.mainCamera() == second);
    }

    TEST_CASE("addSystem attaches a system, and reset detaches it while the scene still has its entities")
    {
        std::vector<std::string> log;
        {
            World scene;
            scene.registry().create("a");
            scene.addSystem<Lifecycle>(log, scene.registry());
            CHECK(log == std::vector<std::string>{ "attach+entities" });

            scene.reset();
            CHECK(log == std::vector<std::string>{ "attach+entities", "detach+entities" });

            log.clear();
            scene.addSystem<Lifecycle>(log, scene.registry());
        }
        CHECK(log == std::vector<std::string>{ "attach", "detach" }); // The destructor resets
    }

    TEST_CASE("addSystem makes the system the registry's context from onAttach until every system has detached")
    {
        bool atAttach = false;
        bool atDetach = false;
        bool seenByLater = false;
        World world;
        world.addSystem<Probe>(atAttach, atDetach);
        world.addSystem<Watcher>(seenByLater); // Detaches after the probe
        CHECK(atAttach);
        CHECK(world.registry().context<Probe>() != nullptr);
        CHECK(world.registry().context<Watcher>() != nullptr);

        world.reset();
        CHECK(atDetach);
        CHECK(seenByLater);
        CHECK(world.registry().context<Probe>() == nullptr);
        CHECK(world.registry().context<Watcher>() == nullptr);
    }

    TEST_CASE("after reset a world takes a system of the same type again")
    {
        bool atAttach = false;
        bool atDetach = false;
        World world;
        world.addSystem<Probe>(atAttach, atDetach);
        world.reset();
        atAttach = false;
        world.addSystem<Probe>(atAttach, atDetach);
        CHECK(atAttach);
        CHECK(world.registry().context<Probe>() != nullptr);
    }

    TEST_CASE("World::begun is true from begin until reset")
    {
        World world;
        CHECK_FALSE(world.begun());
        world.begin();
        CHECK(world.begun());
        world.reset();
        CHECK_FALSE(world.begun());
        world.begin(aegis::world::UpdateMode::Edit);
        CHECK(world.begun());
    }

    TEST_CASE("System::begun is true only for the systems whose onBegin ran")
    {
        SUBCASE("a world begun in Play begins every system")
        {
            World world;
            world.addSystem<Starter<false>>();
            world.addSystem<Starter<true>>();
            CHECK_FALSE(world.registry().context<Starter<false>>()->begun());
            CHECK_FALSE(world.registry().context<Starter<true>>()->begun());
            world.begin();
            CHECK(world.registry().context<Starter<false>>()->begun());
            CHECK(world.registry().context<Starter<true>>()->begun());
        }
        SUBCASE("a world begun in Edit begins only the systems that run in Edit")
        {
            World world;
            world.addSystem<Starter<false>>();
            world.addSystem<Starter<true>>();
            world.begin(aegis::world::UpdateMode::Edit);
            CHECK_FALSE(world.registry().context<Starter<false>>()->begun());
            CHECK(world.registry().context<Starter<true>>()->begun());
        }
    }

    TEST_CASE("each world has a clock of its own, which a reset keeps")
    {
        World first;
        World second;
        first.clock() = aegis::core::FrameClock::fixed(0.5f);
        first.clock().tick(aegis::core::FrameClock::Clock::now());
        CHECK(second.clock().frame() == 0);

        first.reset();
        CHECK(first.clock().isFixed());
        CHECK(first.clock().elapsed() == 0.5);
    }

    TEST_CASE("restoreTime gives the world a saved time, step remainder and time scale")
    {
        World world;
        world.fixedStep().setStep(0.25f);
        world.restoreTime(aegis::world::Time{ .deltaSeconds = 9.0f, .timeScale = 0.5f, .elapsedSeconds = 12.5, .frame = 750, .steps = 49 }, 0.125);
        CHECK(world.timeScale() == 0.5f);
        CHECK(world.fixedStep().remainder() == 0.125);
        CHECK(world.time().deltaSeconds == 0.0f);
        CHECK(world.time().alpha == 0.5f);
        CHECK(world.time().elapsedSeconds == 12.5);
        CHECK(world.time().frame == 750);

        // The next update goes on from there: 0.25 s at half speed completes the step that was half gathered
        world.update(0.25f);
        CHECK(world.time().frame == 751);
        CHECK(world.time().elapsedSeconds == 12.625);
        CHECK(world.time().steps == 50);
    }

    TEST_CASE("Time::beganIn keeps the mode of the begin through updates in the other and a restored time")
    {
        using aegis::world::UpdateMode;
        World world;
        world.begin(UpdateMode::Edit);
        world.update(0.1f, UpdateMode::Play);
        CHECK(world.time().mode == UpdateMode::Play);
        CHECK(world.time().beganIn == UpdateMode::Edit);
        world.restoreTime(aegis::world::Time{}, 0.0);
        CHECK(world.time().beganIn == UpdateMode::Edit);

        world.begin();
        world.update(0.1f, UpdateMode::Edit);
        CHECK(world.time().mode == UpdateMode::Edit);
        CHECK(world.time().beganIn == UpdateMode::Play);

        // A scene change while the play is paused: the world begins again in Edit, and is a paused play still
        world.reset();
        world.begin(UpdateMode::Edit);
        CHECK(world.time().beganIn == UpdateMode::Play);
        CHECK_FALSE(world.begunInPlay());
    }

    TEST_CASE("snapshotSystems asks every system for its live state")
    {
        int count = 0;
        World world;
        world.addSystem<Counter<0>>(count);
        world.addSystem<Counter<1>>(count);
        world.snapshotSystems();
        CHECK(count == 2);
    }
}
