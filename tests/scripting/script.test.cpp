#include <doctest/doctest.h>

import std;
import aegis.assets.data;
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
using aegis::world::World;

struct Numbered
{
    int value{ 0 };
};

// A script whose members the test calls as the script itself would
struct Exposed : Script
{
    using Script::applyPlayerSettings;
    using Script::create;
    using Script::emit;
    using Script::entity;
    using Script::events;
    using Script::find;
    using Script::findAll;
    using Script::gameState;
    using Script::input;
    using Script::loadGame;
    using Script::loadScene;
    using Script::playerData;
    using Script::quit;
    using Script::resetInputBindings;
    using Script::saveGame;
    using Script::savePlayerData;
    using Script::scene;
    using Script::setActionBindings;
    using Script::setAxisBindings;
    using Script::setCursorMode;
    using Script::setTimeScale;
    using Script::spawn;
    using Script::time;
    using Script::world;
};

// Attaches a T, registered under 'name', to 'entity'
template<typename T>
auto attach(world::Registry& registry, std::string_view name, world::Entity entity) -> T&
{
    reflect::TypeRegistry types;
    REQUIRE(registerScript<T>(types, name));
    const auto script = attachScript(registry, types, entity, name);
    REQUIRE(script);
    return dynamic_cast<T&>(**script);
}

template<typename T>
auto attach(world::Registry& registry, std::string_view name) -> T&
{
    return attach<T>(registry, name, registry.create(std::string{ name }));
}

// Opens by moving its own entity up
struct Door : Script
{
    bool created{ false };
    std::optional<bool> createdWhenOpened;

    void onCreate() override { created = true; }
    void open()
    {
        createdWhenOpened = created;
        entity().get<Transform>().location.y += 2.0f;
    }
};

// Opens the Doors of the entities 'doors' names, in its first update
struct DoorOpener : Script
{
    std::vector<EntityRef> doors;
    void onUpdate(float) override
    {
        for (const auto door : std::exchange(doors, {}))
            find(door).script<Door>()->open();
    }
};

// What one hook read over many frames
struct Heard
{
    int presses{ 0 };
    std::vector<int> events;
};

// Keeps what its hooks read, and lets others make it read
struct Listener : Script
{
    Heard inStep;
    Heard inUpdate;

    void listen(Heard& heard) const
    {
        heard.presses += input().keyPressed(platform::Key::Space) ? 1 : 0;
        for (const auto& event : events<Numbered>())
            heard.events.push_back(event.value);
    }
    void onFixedUpdate(float) override { listen(inStep); }
    void onUpdate(float) override { listen(inUpdate); }
};

// Makes the Listener of the entity 'listener' names read, from its own hooks
struct ListenerCaller : Script
{
    EntityRef listener;
    Heard inStep;
    Heard inUpdate;

    void onFixedUpdate(float) override { find(listener).script<Listener>()->listen(inStep); }
    void onUpdate(float) override { find(listener).script<Listener>()->listen(inUpdate); }
};

// What the scripts below did, in order
std::vector<std::string> g_log;

struct OldForm : Script
{
    void onCreate(ScriptContext&) override { g_log.push_back("old.create"); }
    void onFixedUpdate(ScriptContext&, float) override { g_log.push_back("old.fixed"); }
    void onUpdate(ScriptContext&, float) override { g_log.push_back("old.update"); }
    void onDestroy(ScriptContext&) override { g_log.push_back("old.destroy"); }
};

struct NewForm : Script
{
    void onCreate() override { g_log.push_back("new.create"); }
    void onFixedUpdate(float stepSeconds) override
    {
        CHECK(stepSeconds == time().fixedStepSeconds);
        g_log.push_back("new.fixed");
    }
    void onUpdate(float deltaSeconds) override
    {
        CHECK(deltaSeconds == time().deltaSeconds);
        g_log.push_back("new.update");
    }
    void onDestroy() override { g_log.push_back("new.destroy"); }
};

// One hook in each form, and one in both
struct MixedForms : Script
{
    void onCreate(ScriptContext&) override { g_log.push_back("mixed.create"); }
    void onUpdate(float) override { g_log.push_back("mixed.update"); }
    void onDestroy() override { g_log.push_back("mixed.destroy, which must not run"); }
    void onDestroy(ScriptContext&) override { g_log.push_back("mixed.destroy"); }
};

// Keeps what it reads when it ends, through its members and through the context
struct LastWords : Script
{
    struct Ends
    {
        int count{ 0 };
        Heard members;
        Heard context;
    };
    Ends* ends{ nullptr }; // Outlives the script

    void onDestroy(ScriptContext& context) override
    {
        ++ends->count;
        ends->members.presses += input().keyPressed(platform::Key::Space) ? 1 : 0;
        for (const auto& event : events<Numbered>())
            ends->members.events.push_back(event.value);
        ends->context.presses += context.input().keyPressed(platform::Key::Space) ? 1 : 0;
        for (const auto& event : context.events<Numbered>())
            ends->context.events.push_back(event.value);
    }
};

// Destroys 'victim' at once, in its next fixed step or update, and then reads the input itself
struct Killer : Script
{
    world::Entity victim;
    bool inStep{ false };
    std::optional<bool> pressedAfter;

    void kill()
    {
        if (!victim)
            return;
        world().destroy(std::exchange(victim, {}));
        pressedAfter = input().keyPressed(platform::Key::Space);
    }
    void onFixedUpdate(float) override
    {
        if (inStep)
            kill();
    }
    void onUpdate(float) override
    {
        if (!inStep)
            kill();
    }
};

// Keeps what its onCreate reads
struct Newborn : Script
{
    Heard heard;
    void onCreate() override
    {
        heard.presses += input().keyPressed(platform::Key::Space) ? 1 : 0;
        for (const auto& event : events<Numbered>())
            heard.events.push_back(event.value);
    }
};

// A world whose scripts read 'input', driven frame by frame
struct InputFixture
{
    InputFixture() { scene.addSystem<ScriptSystem>(input); }

    // One frame, in which Space is pressed or released if 'space' says so
    void frame(float deltaSeconds, std::optional<platform::KeyAction> space = {})
    {
        input.beginFrame();
        if (space)
            input.apply(platform::KeyEvent{ platform::Key::Space, *space, platform::Modifiers::None });
        scene.update(deltaSeconds);
    }

    platform::InputState input;
    World scene;
};

// Keeps the slots it was asked to save
struct TestSaveGames final : SaveGames
{
    auto save(World&, std::string_view slot) -> std::expected<void, std::string> override
    {
        saved.emplace_back(slot);
        return {};
    }
    std::vector<std::string> saved;
};

// Spawns an empty entity for any scene
struct TestSpawner final : Spawner
{
    auto spawn(World& world, assets::AssetId scene, world::Entity parent) -> std::expected<world::Entity, std::string> override
    {
        scenes.push_back(scene);
        const auto holder = world.registry().create("Holder");
        if (parent)
            REQUIRE(world.registry().addChild(parent, holder));
        return holder;
    }
    std::vector<assets::AssetId> scenes;
};

struct Score
{
    int value{ 1 };
};

struct Best
{
    int value{ 2 };
};
}

TEST_SUITE("scripting::Script")
{
    TEST_CASE("a script calls a method of another entity's script, and that method acts on its own entity")
    {
        World scene;
        auto& registry = scene.registry();
        const auto door = registry.create("Door");
        const auto opener = registry.create("Opener");
        auto& script = attach<Door>(registry, "Door", door);
        attach<DoorOpener>(registry, "DoorOpener", opener).doors = { EntityRef{ registry.get<StableId>(door) } };
        scene.addSystem<ScriptSystem>();
        scene.begin();
        scene.update(0.016f);

        CHECK(script.createdWhenOpened == true);
        CHECK(registry.get<Transform>(door).location == math::Float3{ 0.0f, 2.0f, 0.0f });
        CHECK(registry.get<Transform>(opener).location == math::Float3{ 0.0f });
    }

    TEST_CASE("a method another script calls before the script's onCreate acts on its own entity")
    {
        World scene;
        auto& registry = scene.registry();
        // The opener is between the doors, so it runs before one of them, whichever way the system goes
        const auto first = registry.create("First");
        const auto opener = registry.create("Opener");
        const auto last = registry.create("Last");
        const auto& firstDoor = attach<Door>(registry, "Door", first);
        auto& script = attach<DoorOpener>(registry, "DoorOpener", opener);
        const auto& lastDoor = attach<Door>(registry, "Door", last);
        script.doors = { EntityRef{ registry.get<StableId>(first) }, EntityRef{ registry.get<StableId>(last) } };
        scene.addSystem<ScriptSystem>();
        scene.update(0.016f); // Without a begin: creates and updates entity by entity

        REQUIRE(firstDoor.createdWhenOpened);
        REQUIRE(lastDoor.createdWhenOpened);
        CHECK(*firstDoor.createdWhenOpened != *lastDoor.createdWhenOpened);
        CHECK(registry.get<Transform>(first).location.y == 2.0f);
        CHECK(registry.get<Transform>(last).location.y == 2.0f);
        CHECK(registry.get<Transform>(opener).location.y == 0.0f);
        CHECK(firstDoor.created);
        CHECK(lastDoor.created);
    }

    TEST_CASE("input and events reach each hook, and a method called from it, once at any frame rate")
    {
        for (const float framesPerSecond : { 30.0f, 144.0f })
        {
            CAPTURE(framesPerSecond);
            InputFixture f;
            auto& registry = f.scene.registry();
            const auto entity = registry.create("Listener");
            auto& listener = attach<Listener>(registry, "Listener", entity);
            auto& caller = attach<ListenerCaller>(registry, "ListenerCaller");
            caller.listener = EntityRef{ registry.get<StableId>(entity) };

            // A press every 6 frames: further apart than two steps at 144 updates per second, so none share a step
            constexpr int frames = 120;
            for (int i = 0; i < frames; ++i)
            {
                registry.events().emit(Numbered{ i });
                std::optional<platform::KeyAction> space;
                if (i % 6 == 0)
                    space = platform::KeyAction::Press;
                else if (i % 6 == 3)
                    space = platform::KeyAction::Release;
                f.frame(1.0f / framesPerSecond, space);
            }
            for (int i = 0; i < 10; ++i) // Steps for what still waits
                f.frame(1.0f / framesPerSecond);

            const auto expected = std::views::iota(0, frames) | std::ranges::to<std::vector>();
            for (const auto* heard : { &listener.inStep, &listener.inUpdate, &caller.inStep, &caller.inUpdate })
            {
                CHECK(heard->presses == frames / 6);
                CHECK(heard->events == expected);
            }
        }
    }

    TEST_CASE("outside every hook the input is the frame's, and without a ScriptSystem nothing is down")
    {
        platform::InputState input;
        input.apply(platform::KeyEvent{ platform::Key::Space, platform::KeyAction::Press, platform::Modifiers::None });
        World scene;
        const auto& script = attach<Exposed>(scene.registry(), "Exposed");
        CHECK_FALSE(script.input().keyDown(platform::Key::Space));

        scene.addSystem<ScriptSystem>(input); // After the script was attached
        CHECK(&script.input() == &input);
        scene.update(1.0f); // Several steps
        CHECK(&script.input() == &input);
    }

    TEST_CASE("scripts in the old and the new form run beside each other, and of a hook in both forms the old one")
    {
        g_log.clear();
        World scene;
        scene.fixedStep().setStep(0.25f);
        scene.addSystem<ScriptSystem>();
        const auto entity = scene.registry().create("Both");
        attach<OldForm>(scene.registry(), "OldForm", entity);
        attach<NewForm>(scene.registry(), "NewForm", entity);
        attach<MixedForms>(scene.registry(), "MixedForms", entity);

        scene.begin();
        CHECK(g_log == std::vector<std::string>{ "old.create", "new.create", "mixed.create" });
        g_log.clear();
        scene.update(0.25f);
        CHECK(g_log == std::vector<std::string>{ "old.fixed", "new.fixed", "old.update", "new.update", "mixed.update" });
        g_log.clear();
        scene.registry().destroy(entity);
        CHECK(g_log == std::vector<std::string>{ "old.destroy", "new.destroy", "mixed.destroy" });
    }

    TEST_CASE("an onDestroy reads the input and events of the hook that destroys its entity")
    {
        InputFixture f;
        f.scene.fixedStep().setStep(0.25f);
        auto& registry = f.scene.registry();
        const auto victim = registry.create("Victim");
        LastWords::Ends ends;
        attach<LastWords>(registry, "LastWords", victim).ends = &ends;
        auto& killer = attach<Killer>(registry, "Killer");
        f.scene.begin();

        registry.events().emit(Numbered{ 0 });
        f.frame(0.125f, platform::KeyAction::Press); // No step, so the press and 0 wait for one
        registry.events().emit(Numbered{ 1 });
        killer.victim = victim;

        SUBCASE("in a fixed step: the step's")
        {
            killer.inStep = true;
            f.frame(0.125f);
            CHECK(ends.members.presses == 1);
            CHECK(ends.members.events == std::vector<int>{ 0, 1 });
            CHECK(killer.pressedAfter == true); // Its own input is still the step's
        }
        SUBCASE("in an update: the frame's")
        {
            f.frame(0.125f);
            CHECK(ends.members.presses == 0);
            CHECK(ends.members.events == std::vector<int>{ 1 });
            CHECK(killer.pressedAfter == false);
        }
        CHECK(ends.count == 1);
        CHECK(ends.context.presses == ends.members.presses);
        CHECK(ends.context.events == ends.members.events);
    }

    TEST_CASE("an onCreate in a fixed step reads the step's events and the frame's input")
    {
        InputFixture f;
        f.scene.fixedStep().setStep(0.25f);
        auto& registry = f.scene.registry();
        registry.events().emit(Numbered{ 0 });
        f.frame(0.125f, platform::KeyAction::Press); // No step
        registry.events().emit(Numbered{ 1 });
        const auto& newborn = attach<Newborn>(registry, "Newborn");
        f.frame(0.125f);
        CHECK(newborn.heard.presses == 0);
        CHECK(newborn.heard.events == std::vector<int>{ 0, 1 });
    }

    TEST_CASE("finds entities by ID, by reference and by their components")
    {
        World scene;
        auto& registry = scene.registry();
        const auto& script = attach<Exposed>(registry, "Exposed");
        const auto lamp = registry.create("Lamp");
        registry.add<PointLight>(lamp);
        const auto both = registry.create("Both");
        registry.add<PointLight>(both);
        registry.add<Camera>(both);
        const auto id = registry.get<StableId>(lamp);

        CHECK(script.find(id) == lamp);
        CHECK(script.find(EntityRef{ id }) == lamp);
        CHECK(script.find<PointLight, Camera>() == both);
        const auto lights = script.findAll<PointLight>();
        REQUIRE(lights.size() == 2);
        CHECK(std::ranges::contains(lights, aegis::Entity{ registry, lamp }));
        CHECK(std::ranges::contains(lights, aegis::Entity{ registry, both }));
        CHECK(script.find<PointLight>() == lights.front());

        const auto none = script.find<DirectionalLight>();
        CHECK_FALSE(none);
        CHECK(&none.registry() == &registry);
        CHECK(script.findAll<DirectionalLight>().empty());

        for (const auto light : lights) // The list doesn't change with the world
            registry.destroy(light);
        CHECK(script.findAll<PointLight>().empty());
    }

    TEST_CASE("create makes a root entity at the transform, and spawn a child of the entity it is given")
    {
        World scene;
        auto& registry = scene.registry();
        TestSpawner spawner;
        registry.setContext<Spawner>(spawner);
        const auto& script = attach<Exposed>(registry, "Exposed");

        const auto plain = script.create("Plain");
        CHECK(plain.name() == "Plain");
        CHECK(plain.get<Transform>().scale == math::Float3{ 1.0f });
        const Transform transform{ .location = { 1.0f, 2.0f, 3.0f }, .scale = math::Float3{ 2.0f } };
        const auto placed = script.create("Placed", transform);
        CHECK_FALSE(placed.parent());
        CHECK(placed.get<Transform>().location == transform.location);
        CHECK(placed.get<Transform>().scale == transform.scale);

        const auto child = script.spawn(assets::AssetId{ 7 }, script.entity(), transform);
        CHECK(child.parent() == script.entity());
        CHECK(child.get<Transform>().location == transform.location);
        const auto root = script.spawn(assets::AssetRef<Score>{ assets::AssetId{ 8 } });
        CHECK(root);
        CHECK_FALSE(root.parent());
        CHECK(spawner.scenes == std::vector{ assets::AssetId{ 7 }, assets::AssetId{ 8 } });
    }

    TEST_CASE("asks its world's services for saves, scenes, bindings and settings")
    {
        constexpr assets::AssetId level{ 5 };
        TestSaveGames saves;
        SceneChanges changes;
        InputBindingRequests bindings;
        PlayerSettingsRequests settings;
        World scene;
        auto& registry = scene.registry();
        registry.setContext<SaveGames>(saves);
        registry.setContext<SceneChanges>(changes);
        registry.setContext<InputBindingRequests>(bindings);
        registry.setContext<PlayerSettingsRequests>(settings);
        const auto& script = attach<Exposed>(registry, "Exposed");

        script.saveGame("slot");
        scene.update(0.016f);
        CHECK(saves.saved == std::vector<std::string>{ "slot" });
        script.loadGame("slot");
        const auto loads = saves.takeLoads();
        REQUIRE(loads.size() == 1);
        CHECK(loads[0].slot == "slot");

        CHECK_FALSE(script.scene());
        changes.setScene(scene, level);
        CHECK(script.scene() == level);
        script.loadScene(level);
        const auto requests = changes.takeSceneRequests();
        REQUIRE(requests.size() == 1);
        CHECK(requests[0].scene == level);
        script.loadScene(assets::AssetRef<Score>{ assets::AssetId{ 6 } });
        CHECK(changes.takeSceneRequests().front().scene == assets::AssetId{ 6 });
        script.quit();
        CHECK(changes.takeQuits() == std::vector<World*>{ &scene });

        script.setActionBindings("Jump", { platform::Key::J });
        script.setAxisBindings("MoveY", { { .source = platform::GamepadAxis::LeftY, .scale = -1.0f } });
        script.resetInputBindings();
        const auto asked = bindings.take();
        REQUIRE(asked.size() == 3);
        CHECK(std::get<InputBindingRequests::SetAction>(asked[0]).name == "Jump");
        CHECK(std::get<InputBindingRequests::SetAxis>(asked[1]).name == "MoveY");
        CHECK(std::holds_alternative<InputBindingRequests::Reset>(asked[2]));

        script.applyPlayerSettings();
        CHECK(settings.take());
        script.setTimeScale(0.5f);
        CHECK(scene.timeScale() == 0.5f);
    }

    TEST_CASE("reads and changes the game state and the player data, and asks for the latter's file")
    {
        reflect::TypeRegistry types;
        REQUIRE(registerGameState<Score>(types, "Score"));
        REQUIRE(registerPlayerData<Best>(types, "Best"));
        GameState state{ types };
        PlayerDataSaves saves;
        World scene;
        scene.registry().setContext<GameState>(state);
        const auto& script = attach<Exposed>(scene.registry(), "Exposed");

        script.gameState<Score>().value = 10;
        CHECK(state.get<Score>()->value == 10);
        script.playerData<Best>().value = 20;
        CHECK(state.get<Best>()->value == 20);

        script.savePlayerData<Best>(); // Nothing writes it yet
        scene.update(0.016f);
        const auto failed = script.events<PlayerDataSaved>();
        REQUIRE(failed.size() == 1);
        CHECK(failed[0].type == "Best");
        CHECK_FALSE(failed[0].ok);

        scene.registry().setContext<PlayerDataSaves>(saves);
        script.savePlayerData<Best>();
        const auto requests = saves.take();
        REQUIRE(requests.size() == 1);
        CHECK(requests[0].type->name == "Best");
    }

    TEST_CASE("in a registry without a World each member warns, answers with an event or does nothing")
    {
        constexpr assets::AssetId level{ 5 };
        world::Registry registry;
        const auto entity = registry.create("Lonely");
        const auto& script = attach<Exposed>(registry, "Exposed", entity);

        const test_support::LogCapture log;
        const auto warns = [&](std::string_view text) { return log.warnings.size() == 1 && log.mentions(text); };

        // These work without a World
        CHECK(script.entity() == aegis::Entity{ registry, entity });
        CHECK(&script.world() == &registry);
        CHECK(&script.time() == &registry.time());
        CHECK(script.find(registry.get<StableId>(entity)) == entity);
        CHECK(script.find(EntityRef{ registry.get<StableId>(entity) }) == entity);
        CHECK(script.find<Name>() == entity);
        CHECK(script.findAll<Name>().size() == 1);
        CHECK(script.create("Created"));
        CHECK(registry.entityCount() == 2);

        // These do nothing
        CHECK_FALSE(script.input().firstPressed());
        script.setCursorMode(platform::CursorMode::Captured);
        CHECK_FALSE(script.scene());
        CHECK(log.warnings.empty());

        // These answer with an event
        script.saveGame("slot");
        script.loadGame("slot");
        script.emit(Numbered{ 3 });
        registry.events().swap();
        const auto finished = script.events<SaveGameFinished>();
        REQUIRE(finished.size() == 2);
        CHECK_FALSE(finished[0].load);
        CHECK_FALSE(finished[0].ok);
        CHECK(finished[1].load);
        CHECK_FALSE(finished[1].ok);
        REQUIRE(script.events<Numbered>().size() == 1);
        CHECK(script.events<Numbered>()[0].value == 3);
        CHECK(log.warnings.empty());

        // And these warn
        SUBCASE("setTimeScale")
        {
            script.setTimeScale(0.0f);
            CHECK(warns("time scale"));
            CHECK(script.time().timeScale == 1.0f);
        }
        SUBCASE("spawn")
        {
            const auto none = script.spawn(level);
            CHECK(warns("Cannot spawn"));
            CHECK_FALSE(none);
            CHECK(&none.registry() == &registry);
        }
        SUBCASE("loadScene")
        {
            script.loadScene(level);
            CHECK(warns("Cannot load scene"));
        }
        SUBCASE("quit")
        {
            script.quit();
            CHECK(warns("Cannot quit"));
        }
        SUBCASE("applyPlayerSettings")
        {
            script.applyPlayerSettings();
            CHECK(warns("player's settings"));
        }
        SUBCASE("setActionBindings")
        {
            script.setActionBindings("Jump", { platform::Key::J });
            CHECK(warns("bindings"));
        }
        SUBCASE("setAxisBindings")
        {
            script.setAxisBindings("MoveY", { { .source = platform::GamepadAxis::LeftY } });
            CHECK(warns("bindings"));
        }
        SUBCASE("resetInputBindings")
        {
            script.resetInputBindings();
            CHECK(warns("bindings"));
        }
    }
}
