#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::assets::AssetId;
using aegis::assets::AssetRef;
using aegis::reflect::Node;
using aegis::reflect::TypeInfo;
using aegis::reflect::TypeRegistry;
using aegis::scripting::GameState;
using aegis::serialize::deriveEntityId;
using aegis::serialize::ErrorCode;
using aegis::serialize::InstanceMember;
using aegis::serialize::PendingInstance;
using aegis::serialize::SaveGame;
using aegis::serialize::Scene;
using aegis::serialize::SceneInstance;
using aegis::world::Entity;
using aegis::world::Registry;
using aegis::world::World;

constexpr std::uint64_t propId = 0x00000000000000bb;   // A ball with a lamp below it
constexpr std::uint64_t lampId = 0x00000000000000cc;   // Still loading
constexpr std::uint64_t nestedId = 0x00000000000000dd; // Holds a prop

// A game's component with run-time state: its velocity
struct Ball
{
    float mass{ 1.0f };
    math::Float3 velocity;
};

// A game's component that names another entity
struct Sensor
{
    aegis::EntityRef target;
};

// A game's component at version 2: version 1 called "value" "hp"
struct Gauge
{
    float value{ 0.0f };
};

// A game's script that acts once: whether it has
class Launcher : public aegis::scripting::Script
{
public:
    float force{ 1.0f };
    bool launched{ false };
};

// A game's script that waits twice from its start, and notes the fixed steps it was done in
class Waiter : public aegis::scripting::Script
{
public:
    std::string label;
    aegis::Timer shortWait;
    aegis::Timer longWait;
    std::vector<std::uint64_t> shortEnds;
    std::vector<std::uint64_t> longEnds;

    void onCreate() override
    {
        if (!shortWait.started())
            shortWait.start(0.25f);
        if (!longWait.started())
            longWait.start(1.0f);
    }

    void onFixedUpdate(float stepSeconds) override
    {
        if (shortWait.tick(stepSeconds))
            shortEnds.push_back(time().steps);
        if (longWait.tick(stepSeconds))
            longEnds.push_back(time().steps);
    }
};

// A game's script that gives its entity a Waiter, as its field says, in its first fixed step
class WaiterGiver : public aegis::scripting::Script
{
public:
    void onFixedUpdate(float) override
    {
        if (entity().script<Waiter>())
            return;
        auto* waiter = entity().addScript<Waiter>();
        REQUIRE(waiter);
        waiter->label = "given";
    }
};

// A game's state at version 2, which renamed "points" to "score"
struct RunState
{
    std::int32_t level{ 1 };
    std::int32_t score{ 0 };
    float seconds{ -1.0f }; // A state field
    std::int32_t lives{ 3 };
};

// Another one, registered first and sorted last
struct Stage
{
    std::string name{ "Start" };
};

// Game state whose time limit means something in one mode only, which setting it switches to
enum class Mode
{
    Endless,
    Timed,
};

struct Rules
{
    Mode mode{ Mode::Endless };
    float timeLimit{ 30.0f };
};
}

template<>
struct aegis::reflect::EnumNames<Mode>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, Mode>>({
        { "Endless", Mode::Endless },
        { "Timed", Mode::Timed },
    });
};

namespace
{
// A game's player data
struct Record
{
    float best{ 60.0f };
};

auto registerGameStates(TypeRegistry& types) -> void
{
    auto stage = aegis::scripting::registerGameState<Stage>(types, "Stage");
    REQUIRE(stage.has_value());
    REQUIRE(stage->field("name", &Stage::name).status().has_value());
    auto run = aegis::scripting::registerGameState<RunState>(types, "RunState");
    REQUIRE(run.has_value());
    run->field("level", &RunState::level).field("score", &RunState::score).field("seconds", &RunState::seconds).state().field("lives", &RunState::lives);
    run->version(2).migration(1, [](Node& fields) -> std::expected<void, aegis::reflect::Error> {
        fields.rename("points", "score");
        return {};
    });
    REQUIRE(run->status().has_value());
    auto record = aegis::scripting::registerPlayerData<Record>(types, "Record");
    REQUIRE(record.has_value());
    REQUIRE(record->field("best", &Record::best).status().has_value());
}

auto registerTypes(TypeRegistry& types) -> void
{
    registerGameStates(types);
    REQUIRE(aegis::world::registerComponents(types).has_value());
    REQUIRE(aegis::serialize::registerComponents(types).has_value());
    auto ball = aegis::world::registerComponent<Ball>(types, "Ball");
    REQUIRE(ball.has_value());
    REQUIRE(ball->field("mass", &Ball::mass).field("velocity", &Ball::velocity).state().status().has_value());
    auto sensor = aegis::world::registerComponent<Sensor>(types, "Sensor");
    REQUIRE(sensor.has_value());
    REQUIRE(sensor->field("target", &Sensor::target).status().has_value());
    auto gauge = aegis::world::registerComponent<Gauge>(types, "Gauge");
    REQUIRE(gauge.has_value());
    gauge->field("value", &Gauge::value).version(2).migration(1, [](Node& fields) -> std::expected<void, aegis::reflect::Error> {
        fields.rename("hp", "value");
        return {};
    });
    REQUIRE(gauge->status().has_value());
    auto launcher = aegis::scripting::registerScript<Launcher>(types, "Launcher");
    REQUIRE(launcher.has_value());
    REQUIRE(launcher->field("force", &Launcher::force).field("launched", &Launcher::launched).state().status().has_value());
    auto waiter = aegis::scripting::registerScript<Waiter>(types, "Waiter");
    REQUIRE(waiter.has_value());
    REQUIRE(waiter->field("label", &Waiter::label).field("shortWait", &Waiter::shortWait).state().field("longWait", &Waiter::longWait).state().status().has_value());
    REQUIRE(aegis::scripting::registerScript<WaiterGiver>(types, "WaiterGiver").has_value());
}

auto sceneText(std::uint64_t id, std::string_view entities) -> std::string
{
    return std::format(R"({{
  "type": "Scene",
  "id": "{:016x}",
  "version": 1,
  "types": {{ "Ball": 1, "PointLight": 1, "SceneInstance": 1, "Sensor": 1, "Transform": 1 }},
  "entities": [
{}
  ]
}}
)",
        id, entities);
}

constexpr std::string_view propEntities = R"(
    { "id": "0000000000000001", "name": "Ball", "children": ["0000000000000002"], "components": { "Ball": { "mass": 2 } } },
    { "id": "0000000000000002", "name": "Lamp", "components": { "PointLight": { "intensity": 50 } } },)";

// The nested scene's sensor names the ball of the prop it holds, by its ID in the nested scene
auto nestedEntities() -> std::string
{
    return std::format(R"(
    {{ "id": "0000000000000005", "name": "Prop", "components": {{ "SceneInstance": {{ "scene": "00000000000000bb" }} }} }},
    {{ "id": "0000000000000006", "name": "Sensor", "components": {{ "Sensor": {{ "target": "{:016x}" }} }} }},)",
        deriveEntityId(5, 1));
}

// The scenes of a test, which `prepare` hands to the instances that name them as the asset library does
class Scenes
{
public:
    explicit Scenes(const TypeRegistry& types) :
        m_types{ types }
    {
    }

    auto add(std::uint64_t id, std::string_view entities) -> void
    {
        auto scene = aegis::serialize::parseScene(sceneText(id, entities), m_types);
        REQUIRE(scene.has_value());
        m_refs.insert_or_assign(id, AssetRef<Scene>::ready(AssetId{ id }, std::make_shared<Scene>(std::move(*scene))));
    }

    auto addPending(std::uint64_t id) -> void
    {
        m_refs.insert_or_assign(id, AssetRef<Scene>{ AssetId{ id }, std::make_shared<aegis::assets::AssetSlot<Scene>>() });
    }

    auto publish(std::uint64_t id, std::string_view entities) -> void
    {
        auto scene = aegis::serialize::parseScene(sceneText(id, entities), m_types);
        REQUIRE(scene.has_value());
        auto& slot = *m_refs.at(id).slot();
        slot.value = std::make_shared<Scene>(std::move(*scene));
        slot.state = aegis::assets::AssetState::Ready;
    }

    auto ref(std::uint64_t id) const -> AssetRef<Scene> { return m_refs.at(id); }

    auto prepare() const -> aegis::serialize::PrepareComponent
    {
        return [this](const aegis::reflect::TypeInfo& type, void* component) {
            if (type.type != typeid(SceneInstance))
                return;
            auto& instance = *static_cast<SceneInstance*>(component);
            if (auto it = m_refs.find(instance.scene.id().value); it != m_refs.end())
                instance.scene = it->second;
        };
    }

private:
    const TypeRegistry& m_types;
    std::map<std::uint64_t, AssetRef<Scene>> m_refs;
};

auto entity(Registry& registry, std::uint64_t id) -> Entity
{
    const Entity found = registry.find(aegis::StableId{ id });
    REQUIRE(found);
    return found;
}

// A save game file of version 2 of an empty world with these "types" and this "gameState"
auto gameStateText(std::string_view types, std::string_view gameState) -> std::string
{
    return std::format(R"({{ "type": "SaveGame", "id": "0000000000000000", "version": 2, "types": {{ {} }}, "time": {{ "elapsedSeconds": 0, "frame": 0, "steps": 0, "stepRemainder": 0, "timeScale": 1 }}, "gameState": {{ {} }}, "entities": [] }})",
        types, gameState);
}

auto saveText(World& world, const TypeRegistry& types) -> std::string
{
    auto saveGame = aegis::serialize::snapshot(world, types);
    REQUIRE(saveGame.has_value());
    return aegis::serialize::writeSaveGame(*saveGame).value();
}

// The IDs of the world built by buildWorld
constexpr std::uint64_t rootId = 0x0000000000000100;
constexpr std::uint64_t movedHolder = 0x0000000000000010;
constexpr std::uint64_t trimmedHolder = 0x0000000000000020;
constexpr std::uint64_t nestedHolder = 0x0000000000000030;
constexpr std::uint64_t pendingHolder = 0x0000000000000040;

// A world with a root entity whose sensor names a member, a spawned prop whose ball has moved, one whose lamp was
// destroyed, a nested instance, a pending instance, state fields and a time scale of 0
auto buildWorld(World& world, const TypeRegistry& types, const Scenes& scenes) -> void
{
    Registry& registry = world.registry();
    const Entity root = registry.createWithId(rootId, "Root");
    const auto prepare = scenes.prepare();
    REQUIRE(aegis::serialize::instantiate(registry, types, scenes.ref(propId), root, prepare, movedHolder).has_value());
    REQUIRE(aegis::serialize::instantiate(registry, types, scenes.ref(propId), root, prepare, trimmedHolder).has_value());
    REQUIRE(aegis::serialize::instantiate(registry, types, scenes.ref(nestedId), Entity{}, prepare, nestedHolder).has_value());
    REQUIRE(aegis::serialize::instantiate(registry, types, scenes.ref(lampId), Entity{}, prepare, pendingHolder).has_value());

    const Entity ball = entity(registry, deriveEntityId(movedHolder, 1));
    registry.get<aegis::Transform>(ball).location = math::Float3{ 1.0f, 2.0f, 3.0f };
    registry.get<Ball>(ball).velocity = math::Float3{ 0.0f, -3.0f, 0.0f };
    registry.destroyKeepingChildren(entity(registry, deriveEntityId(trimmedHolder, 2)));
    registry.add<Sensor>(root, Sensor{ aegis::EntityRef{ deriveEntityId(movedHolder, 1) } });
    auto script = aegis::scripting::attachScript(registry, types, root, "Launcher");
    REQUIRE(script.has_value());
    static_cast<Launcher*>(*script)->force = 5.0f;
    static_cast<Launcher*>(*script)->launched = true;

    for (int i = 0; i < 3; ++i)
        world.update(0.025f);
    world.setTimeScale(0.0f);
}
}

TEST_SUITE("serialize::save games")
{
    TEST_CASE("a save game round-trips a world with moved, destroyed, nested and pending instance members")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, propEntities);
        scenes.add(nestedId, nestedEntities());
        scenes.addPending(lampId);
        World original;
        buildWorld(original, types, scenes);

        const std::string text = saveText(original, types);
        auto parsed = aegis::serialize::parseSaveGame(text, types);
        REQUIRE(parsed.has_value());
        World restored;
        REQUIRE(aegis::serialize::restore(restored, types, *parsed, scenes.prepare()).has_value());
        CHECK(saveText(restored, types) == text);

        // Every entity came back from the file, none from instantiating a holder's scene again
        Registry& registry = restored.registry();
        CHECK(registry.entityCount() == original.registry().entityCount());
        const Entity ball = entity(registry, deriveEntityId(movedHolder, 1));
        CHECK(registry.get<aegis::Transform>(ball).location == math::Float3{ 1.0f, 2.0f, 3.0f });
        CHECK(registry.get<Ball>(ball).velocity == math::Float3{ 0.0f, -3.0f, 0.0f });
        CHECK(registry.get<InstanceMember>(ball).holder == movedHolder);
        CHECK(registry.get<InstanceMember>(ball).localId == 1);
        CHECK(registry.get<aegis::Parent>(ball).entity == entity(registry, movedHolder));
        CHECK_FALSE(registry.find(aegis::StableId{ deriveEntityId(trimmedHolder, 2) }));
        const std::uint64_t nestedProp = deriveEntityId(nestedHolder, 5);
        CHECK(registry.get<InstanceMember>(entity(registry, deriveEntityId(nestedProp, 1))).holder == nestedProp);
        CHECK(registry.get<Sensor>(entity(registry, rootId)).target.id.value == deriveEntityId(movedHolder, 1));
        CHECK(registry.get<Sensor>(entity(registry, deriveEntityId(nestedHolder, 6))).target.id.value == deriveEntityId(nestedProp, 1));
        const auto& entries = registry.get<aegis::scripting::Scripts>(entity(registry, rootId)).entries;
        REQUIRE(entries.size() == 1);
        CHECK(static_cast<Launcher*>(entries[0].script.get())->force == 5.0f);
        CHECK(static_cast<Launcher*>(entries[0].script.get())->launched);

        CHECK(restored.timeScale() == 0.0f);
        CHECK(restored.time().elapsedSeconds == original.time().elapsedSeconds);
        CHECK(restored.time().frame == 3);
        CHECK(restored.time().steps == original.time().steps);
        CHECK(restored.fixedStep().remainder() == original.fixedStep().remainder());

        // The pending holder gets its entities once its scene has published
        const Entity holder = entity(registry, pendingHolder);
        CHECK(registry.has<PendingInstance>(holder));
        scenes.publish(lampId, R"(    { "id": "0000000000000003", "name": "Lamp", "components": { "PointLight": {} } },)");
        CHECK(aegis::serialize::placePendingInstances(registry, types, scenes.prepare()) == 1);
        CHECK(registry.get<InstanceMember>(entity(registry, deriveEntityId(pendingHolder, 3))).holder == pendingHolder);
    }

    TEST_CASE("a save game round-trips an empty world")
    {
        TypeRegistry types;
        registerTypes(types);
        World original;
        const std::string text = saveText(original, types);
        CHECK(text.contains("\"type\": \"SaveGame\""));
        auto parsed = aegis::serialize::parseSaveGame(text, types);
        REQUIRE(parsed.has_value());
        CHECK(parsed->entities.empty());
        World restored;
        REQUIRE(aegis::serialize::restore(restored, types, *parsed).has_value());
        CHECK(saveText(restored, types) == text);
    }

    TEST_CASE("a save game keeps what a script hid and showed, in a scene instance too")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, propEntities);
        World original;
        Registry& before = original.registry();
        const Entity plain = before.createWithId(rootId, "Plain");
        REQUIRE(aegis::serialize::instantiate(before, types, scenes.ref(propId), plain, scenes.prepare(), movedHolder).has_value());
        const std::uint64_t member = deriveEntityId(movedHolder, 1);
        const std::uint64_t other = deriveEntityId(movedHolder, 2);
        aegis::Entity{ before, plain }.setHidden(true);
        aegis::Entity{ before, entity(before, member) }.setHidden(true);
        aegis::Entity{ before, entity(before, other) }.setHidden(true);
        aegis::Entity{ before, entity(before, other) }.setHidden(false);

        auto parsed = aegis::serialize::parseSaveGame(saveText(original, types), types);
        REQUIRE(parsed.has_value());
        World restored;
        REQUIRE(aegis::serialize::restore(restored, types, *parsed, scenes.prepare()).has_value());
        Registry& after = restored.registry();
        CHECK(aegis::Entity{ after, entity(after, rootId) }.hidden());
        CHECK(aegis::Entity{ after, entity(after, member) }.hidden());
        CHECK_FALSE(aegis::Entity{ after, entity(after, other) }.hidden());
    }

    TEST_CASE("a save game keeps the tint a script gave an entity, in a scene instance too")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, propEntities);
        World original;
        Registry& before = original.registry();
        const Entity plain = before.createWithId(rootId, "Plain");
        REQUIRE(aegis::serialize::instantiate(before, types, scenes.ref(propId), plain, scenes.prepare(), movedHolder).has_value());
        const std::uint64_t member = deriveEntityId(movedHolder, 1);
        before.add<aegis::Tint>(entity(before, member), aegis::Tint{ .color = { 1.0f, 0.5f, 0.0f }, .emissive = { 4.0f, 0.0f, 2.0f } });

        auto parsed = aegis::serialize::parseSaveGame(saveText(original, types), types);
        REQUIRE(parsed.has_value());
        World restored;
        REQUIRE(aegis::serialize::restore(restored, types, *parsed, scenes.prepare()).has_value());
        Registry& after = restored.registry();
        REQUIRE(after.has<aegis::Tint>(entity(after, member)));
        const auto& tint = after.get<aegis::Tint>(entity(after, member));
        CHECK(tint.color == math::Float3{ 1.0f, 0.5f, 0.0f });
        CHECK(tint.emissive == math::Float3{ 4.0f, 0.0f, 2.0f });
        CHECK_FALSE(after.has<aegis::Tint>(entity(after, rootId)));
    }

    TEST_CASE("a save game keeps a timer: one that runs ends in the step it would have, one that is over stays over")
    {
        TypeRegistry types;
        registerTypes(types);
        const auto play = [](World& world, int frames) {
            for (int frame = 0; frame < frames; ++frame)
                world.update(0.03f); // Not a multiple of the steps, so the save falls between two
        };

        World original;
        const Entity waiting = original.registry().createWithId(rootId, "Waiting");
        auto script = aegis::scripting::attachScript(original.registry(), types, waiting, "Waiter");
        REQUIRE(script.has_value());
        original.addSystem<aegis::scripting::ScriptSystem>();
        original.begin();
        play(original, 17); // 0.51 s
        auto parsed = aegis::serialize::parseSaveGame(saveText(original, types), types);
        REQUIRE(parsed.has_value());

        World restored;
        REQUIRE(aegis::serialize::restore(restored, types, *parsed).has_value());
        restored.addSystem<aegis::scripting::ScriptSystem>();
        restored.begin();
        play(original, 50);
        play(restored, 50);

        const auto& ranOn = static_cast<const Waiter&>(**script);
        const auto& entries = restored.registry().get<aegis::scripting::Scripts>(entity(restored.registry(), rootId)).entries;
        REQUIRE(entries.size() == 1);
        const auto& loaded = static_cast<const Waiter&>(*entries[0].script);
        CHECK(ranOn.shortEnds == std::vector<std::uint64_t>{ 15 });
        CHECK(ranOn.longEnds == std::vector<std::uint64_t>{ 60 });
        CHECK(loaded.shortEnds.empty());
        CHECK(loaded.longEnds == ranOn.longEnds);
    }

    TEST_CASE("a save game keeps a script that was added while playing, with its fields and state, and the restored world runs it")
    {
        TypeRegistry types;
        registerTypes(types);
        const auto play = [](World& world, int frames) {
            for (int frame = 0; frame < frames; ++frame)
                world.update(0.03f);
        };

        World original;
        original.registry().setContext<const TypeRegistry>(types);
        const aegis::Entity given{ original.registry(), original.registry().createWithId(rootId, "Given") };
        REQUIRE(given.addScript<WaiterGiver>());
        original.addSystem<aegis::scripting::ScriptSystem>();
        original.begin();
        play(original, 17); // 0.51 s: its short wait is over, its long one runs
        auto parsed = aegis::serialize::parseSaveGame(saveText(original, types), types);
        REQUIRE(parsed.has_value());

        World restored;
        restored.registry().setContext<const TypeRegistry>(types);
        REQUIRE(aegis::serialize::restore(restored, types, *parsed).has_value());
        restored.addSystem<aegis::scripting::ScriptSystem>();
        restored.begin();
        play(original, 50);
        play(restored, 50);

        const auto* ranOn = given.script<Waiter>();
        REQUIRE(ranOn);
        const aegis::Entity again{ restored.registry(), entity(restored.registry(), rootId) };
        const auto& entries = again.get<aegis::scripting::Scripts>().entries;
        REQUIRE(entries.size() == 2);
        CHECK(entries[1].name == "Waiter");
        const auto* loaded = again.script<Waiter>();
        REQUIRE(loaded);
        CHECK(loaded->label == "given");
        CHECK(ranOn->shortEnds.size() == 1);
        CHECK(loaded->shortEnds.empty());
        REQUIRE(loaded->longEnds.size() == 1);
        CHECK(loaded->longEnds == ranOn->longEnds);
    }

    TEST_CASE("a save game brings the game state back into the same instances, and leaves player data out")
    {
        TypeRegistry types;
        registerTypes(types);
        GameState state{ types };
        auto& run = *state.get<RunState>();
        run = { .level = 3, .score = 1200, .seconds = 41.5f, .lives = 1 };
        state.get<Stage>()->name = "Cave";
        state.get<Record>()->best = 50.0f;
        World original;
        original.registry().setContext<GameState>(state);

        const std::string text = saveText(original, types);
        CHECK(text.contains(R"("types": {
    "RunState": 2,
    "Stage": 1
  })"));
        CHECK(text.contains(R"("gameState": {
    "RunState": {
      "level": 3,
      "score": 1200,
      "seconds": 41.5,
      "lives": 1
    },
    "Stage": {
      "name": "Cave"
    }
  })"));
        CHECK_FALSE(text.contains("Record"));

        run = {};
        state.get<Stage>()->name = "Tower";
        state.get<Record>()->best = 40.0f;
        auto parsed = aegis::serialize::parseSaveGame(text, types);
        REQUIRE(parsed.has_value());
        World restored;
        restored.registry().setContext<GameState>(state);
        std::vector<std::string> prepared;
        const auto prepare = [&](const TypeInfo& type, void* object) {
            CHECK(object == state.find(type.type));
            prepared.push_back(type.name);
        };
        REQUIRE(aegis::serialize::restore(restored, types, *parsed, prepare).has_value());
        CHECK(prepared == std::vector<std::string>{ "RunState", "Stage" });
        CHECK(state.get<RunState>() == &run);
        CHECK(run.level == 3);
        CHECK(run.score == 1200);
        CHECK(run.seconds == 41.5f);
        CHECK(run.lives == 1);
        CHECK(state.get<Stage>()->name == "Cave");
        CHECK(state.get<Record>()->best == 40.0f);
        CHECK(saveText(restored, types) == text);

        World alone; // Outside an engine: no store to set
        CHECK(aegis::serialize::restore(alone, types, *parsed).has_value());
    }

    TEST_CASE("game state from an older version of its type is migrated, what it lacks gets the default, and a type not saved stays")
    {
        TypeRegistry types;
        registerTypes(types);
        GameState state{ types };
        *state.get<RunState>() = { .level = 9, .score = 9, .seconds = 9.0f, .lives = 9 };
        state.get<Stage>()->name = "Tower";
        World world;
        world.registry().setContext<GameState>(state);
        auto parsed = aegis::serialize::parseSaveGame(gameStateText(R"("RunState": 1)", R"("RunState": { "points": 700 })"), types);
        REQUIRE(parsed.has_value());
        REQUIRE(aegis::serialize::restore(world, types, *parsed).has_value());
        CHECK(state.get<RunState>()->score == 700);
        CHECK(state.get<RunState>()->level == 1);
        CHECK(state.get<RunState>()->seconds == -1.0f);
        CHECK(state.get<RunState>()->lives == 3);
        CHECK(state.get<Stage>()->name == "Tower");
    }

    TEST_CASE("a restored game state is in its saved mode, whatever the setters of the other mode's fields do")
    {
        TypeRegistry types;
        registerTypes(types);
        auto builder = aegis::scripting::registerGameState<Rules>(types, "Rules");
        REQUIRE(builder.has_value());
        builder->field("mode", &Rules::mode)
            .property("timeLimit", [](const Rules& rules) { return rules.timeLimit; }, [](Rules& rules, float limit) { rules = { .mode = Mode::Timed, .timeLimit = limit }; })
            .activeWhen("mode", Mode::Timed);
        REQUIRE(builder->status().has_value());
        GameState state{ types };
        World original;
        original.registry().setContext<GameState>(state);
        const std::string text = saveText(original, types);
        CHECK_FALSE(text.contains("timeLimit"));

        *state.get<Rules>() = { .mode = Mode::Timed, .timeLimit = 90.0f };
        auto parsed = aegis::serialize::parseSaveGame(text, types);
        REQUIRE(parsed.has_value());
        World restored;
        restored.registry().setContext<GameState>(state);
        REQUIRE(aegis::serialize::restore(restored, types, *parsed).has_value());
        CHECK(state.get<Rules>()->mode == Mode::Endless);
        CHECK(state.get<Rules>()->timeLimit == 30.0f);
    }

    TEST_CASE("a restore that fails leaves the game state as it was")
    {
        TypeRegistry types;
        registerTypes(types);
        GameState state{ types };
        World world;
        world.registry().setContext<GameState>(state);

        // A value that does not fit its field, after one that does
        auto refused = aegis::serialize::parseSaveGame(gameStateText(R"("RunState": 2)", R"("RunState": { "level": 5, "lives": 3000000000 })"), types);
        REQUIRE(refused.has_value());
        auto failed = aegis::serialize::restore(world, types, *refused);
        REQUIRE_FALSE(failed.has_value());
        CHECK(failed.error().code == ErrorCode::InvalidValue);
        CHECK(state.get<RunState>()->level == 1);

        // An entity that fails, beside game state that reads
        auto broken = aegis::serialize::parseSaveGame(gameStateText(R"("RunState": 2)", R"("RunState": { "level": 5 })"), types);
        REQUIRE(broken.has_value());
        broken->entities.push_back({ .entity = { .id = 1, .children = { 2 } } });
        failed = aegis::serialize::restore(world, types, *broken);
        REQUIRE_FALSE(failed.has_value());
        CHECK(failed.error().code == ErrorCode::MissingEntity);
        CHECK(state.get<RunState>()->level == 1);
        CHECK(world.registry().entityCount() == 0);
    }

    TEST_CASE("snapshotting asks every system for its live state first")
    {
        // A system that keeps a ball's velocity outside its component, as a physics engine does
        class Simulation : public aegis::world::System
        {
        public:
            void onSnapshot(Registry& registry) override
            {
                for (const auto handle : registry.view<Ball>())
                    registry.get<Ball>(Entity{ handle }).velocity = math::Float3{ 7.0f, 0.0f, 0.0f };
            }
        };

        TypeRegistry types;
        registerTypes(types);
        World world;
        world.addSystem<Simulation>();
        const Entity ball = world.registry().createWithId(0x0000000000000001, "Ball");
        world.registry().add<Ball>(ball);
        auto saveGame = aegis::serialize::snapshot(world, types);
        REQUIRE(saveGame.has_value());
        CHECK(aegis::serialize::writeSaveGame(*saveGame).value().contains(R"("velocity": [7, 0, 0])"));
    }

    TEST_CASE("a restore leaves a world with entities untouched and nothing behind when it fails")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, propEntities);
        scenes.add(nestedId, nestedEntities());
        scenes.addPending(lampId);
        World original;
        buildWorld(original, types, scenes);
        auto saveGame = aegis::serialize::snapshot(original, types);
        REQUIRE(saveGame.has_value());

        World busy;
        busy.registry().createWithId(0x0000000000000001, "Existing");
        auto refused = aegis::serialize::restore(busy, types, *saveGame, scenes.prepare());
        REQUIRE_FALSE(refused.has_value());
        CHECK(refused.error().code == ErrorCode::NotEmpty);
        CHECK(busy.registry().entityCount() == 1);

        // A value its field's setter refuses fails late, once other entities exist
        SaveGame broken = *saveGame;
        broken.entities.back().entity.components.front().fields = Node::makeObject();
        broken.entities.back().entity.components.front().fields.add("nope", Node::makeBool(true));
        World empty;
        auto failed = aegis::serialize::restore(empty, types, broken, scenes.prepare());
        REQUIRE_FALSE(failed.has_value());
        CHECK(failed.error().code == ErrorCode::UnknownField);
        CHECK(empty.registry().entityCount() == 0);
        CHECK(empty.timeScale() == 1.0f);
    }

    TEST_CASE("a save game file that cannot be read fails with the reason")
    {
        struct Case
        {
            std::string_view name;
            std::string_view header;
            std::string_view entities;
            ErrorCode code;
        };
        const auto cases = std::to_array<Case>({
            { "a newer layout version", R"("version": 3, "types": { "Ball": 1 })", "", ErrorCode::UnsupportedVersion },
            { "a newer type version", R"("version": 1, "types": { "Ball": 2 })", R"({ "id": "0000000000000001", "components": { "Ball": {} } })", ErrorCode::UnsupportedVersion },
            { "an unknown type", R"("version": 1, "types": { "Rocket": 1 })", "", ErrorCode::UnknownType },
            { "a member whose holder is missing", R"("version": 1, "types": {})", R"({ "id": "0000000000000001", "member": { "holder": "0000000000000009", "localId": "0000000000000002" } })", ErrorCode::MissingEntity },
            { "a member whose holder holds no instance", R"("version": 1, "types": {})", R"({ "id": "0000000000000001", "member": { "holder": "0000000000000009", "localId": "0000000000000002" } }, { "id": "0000000000000009" })", ErrorCode::MissingEntity },
            { "a pending entity without an instance", R"("version": 1, "types": {})", R"({ "id": "0000000000000001", "pending": true })", ErrorCode::InvalidData },
            { "a negative step remainder", R"("version": 1, "types": {}, "time": { "elapsedSeconds": 0, "frame": 0, "steps": 0, "stepRemainder": -1, "timeScale": 1 })", "", ErrorCode::InvalidData },
            { "no game state in version 2", R"("version": 2, "types": {})", "", ErrorCode::InvalidData },
            { "an unknown game state type", R"("version": 2, "types": { "Rocket": 1 }, "gameState": { "Rocket": {} })", "", ErrorCode::UnknownType },
            { "an unknown game state field", R"("version": 2, "types": { "RunState": 2 }, "gameState": { "RunState": { "fuel": 1 } })", "", ErrorCode::UnknownField },
            { "a newer game state version", R"("version": 2, "types": { "RunState": 3 }, "gameState": { "RunState": {} })", "", ErrorCode::UnsupportedVersion },
            { "game state missing from the types", R"("version": 2, "types": {}, "gameState": { "RunState": {} })", "", ErrorCode::InvalidData },
            { "player data as game state", R"("version": 2, "types": { "Record": 1 }, "gameState": { "Record": { "best": 1 } })", "", ErrorCode::InvalidData },
            { "a component as game state", R"("version": 2, "types": { "Ball": 1 }, "gameState": { "Ball": {} })", "", ErrorCode::InvalidData },
            { "a scene file", R"("version": 1, "types": {})", "", ErrorCode::WrongType },
        });

        TypeRegistry types;
        registerTypes(types);
        for (const auto& c : cases)
        {
            CAPTURE(c.name);
            const bool hasTime = std::string_view{ c.header }.contains("\"time\"");
            const std::string text = std::format(R"({{ "type": "{}", "id": "0000000000000000", {}{}, "entities": [{}] }})", c.code == ErrorCode::WrongType ? "Scene" : "SaveGame",
                c.header, hasTime ? "" : R"(, "time": { "elapsedSeconds": 0, "frame": 0, "steps": 0, "stepRemainder": 0, "timeScale": 1 })", c.entities);
            auto parsed = aegis::serialize::parseSaveGame(text, types);
            REQUIRE_FALSE(parsed.has_value());
            CAPTURE(aegis::serialize::describe(parsed.error()));
            CHECK(parsed.error().code == c.code);
        }
    }

    TEST_CASE("keeps loading the golden save game file of version 1 through its type migrations, with the game state as it was")
    {
        TypeRegistry types;
        registerTypes(types);
        std::ifstream file{ std::filesystem::path{ AEGIS_TEST_GOLDEN_DIR } / "save_game.save", std::ios::binary };
        REQUIRE(file.good());
        const std::string text{ std::istreambuf_iterator<char>{ file }, {} };
        auto parsed = aegis::serialize::parseSaveGame(text, types);
        REQUIRE(parsed.has_value());

        Scenes scenes{ types };
        scenes.addPending(lampId);
        GameState state{ types };
        state.get<RunState>()->level = 7;
        World world;
        world.registry().setContext<GameState>(state);
        REQUIRE(aegis::serialize::restore(world, types, *parsed, scenes.prepare()).has_value());
        CHECK(state.get<RunState>()->level == 7);
        Registry& registry = world.registry();
        CHECK(registry.entityCount() == 4);
        const Entity ball = entity(registry, 0x8c2d41f07e9a3b15);
        CHECK(registry.get<Gauge>(ball).value == 0.5f);
        CHECK(registry.get<Ball>(ball).velocity == math::Float3{ 0.0f, -3.0f, 0.0f });
        CHECK(registry.get<InstanceMember>(ball).holder == 0x3b0f5e2a9c1d4e77);
        CHECK(registry.get<InstanceMember>(ball).localId == 0x7a21e4c90d3b5f86);
        CHECK(registry.get<aegis::Parent>(ball).entity == entity(registry, 0x3b0f5e2a9c1d4e77));
        CHECK(registry.has<PendingInstance>(entity(registry, 0x5e1c7a90b4d2f368)));
        const auto& entries = registry.get<aegis::scripting::Scripts>(entity(registry, 0x1c5e09b7f3a8d264)).entries;
        REQUIRE(entries.size() == 1);
        CHECK(static_cast<Launcher*>(entries[0].script.get())->launched);
        CHECK(world.time().elapsedSeconds == 12.5);
        CHECK(world.time().frame == 750);
        CHECK(world.time().steps == 749);
        CHECK(world.fixedStep().remainder() == 0.004);
        CHECK(world.timeScale() == 0.5f);

        const std::string saved = saveText(world, types);
        CHECK(saved.contains(R"("Gauge": 2)"));
        CHECK(saved.contains(R"("value": 0.5)"));
    }
}
