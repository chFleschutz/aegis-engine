#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;
import test_support;

// Script::spawn, find and emit, and Entity::destroy, together, in a headless world: a Spawner over serialize::instantiate
// stands in for the engine's, which instantiates through the asset library the same way.
namespace
{
using aegis::StableId;
using aegis::Transform;
using aegis::assets::AssetId;
using aegis::assets::AssetRef;
using aegis::reflect::TypeRegistry;
using aegis::scripting::Script;
using aegis::serialize::Scene;
using aegis::world::Entity;
using aegis::world::World;

constexpr std::uint64_t prefabId = 0x00000000000000bb;
constexpr std::uint64_t lampId = 0x00000000000000cc; // The prefab's entities: the lamp names the gate and has a Dimmer
constexpr std::uint64_t gateId = 0x00000000000000cd;

// A game's component that names another entity
struct Sensor
{
    aegis::EntityRef target;
};

// The prefab's own script: keeps what it finds in onCreate, its field and the Transform of its instance's holder, as
// whoever spawned it set them up
struct Dimmer : Script
{
    float level{ 0.0f };
    std::optional<float> createdLevel;
    aegis::math::Float3 createdAt;

    void onCreate() override
    {
        createdLevel = level;
        createdAt = entity().parent().get<Transform>().location;
    }
};

// Instantiates the scenes it was given, by ID
class SceneSpawner final : public aegis::scripting::Spawner
{
public:
    explicit SceneSpawner(const TypeRegistry& types) :
        m_types{ types }
    {
    }

    void add(AssetRef<Scene> scene) { m_scenes.insert_or_assign(scene.id().value, std::move(scene)); }

    auto spawn(World& world, AssetId scene, Entity parent) -> std::expected<Entity, std::string> override
    {
        const auto found = m_scenes.find(scene.value);
        if (found == m_scenes.end())
            return std::unexpected{ std::format("no scene {}", scene) };
        auto holder = aegis::serialize::instantiate(world.registry(), m_types, found->second, parent);
        if (!holder)
            return std::unexpected{ holder.error().message };
        ++spawned;
        return *holder;
    }

    int spawned{ 0 };

private:
    const TypeRegistry& m_types;
    std::unordered_map<std::uint64_t, AssetRef<Scene>> m_scenes;
};

// What PrefabSpawner tells the world it spawned
struct Spawned
{
    Entity holder;
};

template<typename T>
auto scriptOf(aegis::world::Registry& registry, Entity entity) -> T&
{
    return *dynamic_cast<T*>(registry.get<aegis::scripting::Scripts>(entity).entries[0].script.get());
}

// The world's copy of the prefab's entity `localId` in the instance that 'holder' holds
auto memberOf(const aegis::world::Registry& registry, Entity holder, std::uint64_t localId) -> Entity
{
    return registry.find(StableId{ aegis::serialize::deriveEntityId(registry.get<StableId>(holder).value, localId) });
}

// Spawns its prefab field as its own child in its first update, sets it up and announces it; destroys it when asked
struct PrefabSpawner : Script
{
    AssetRef<Scene> prefab;
    aegis::Entity holder;
    bool done{ false }; // Spawned, also once the holder is gone
    bool destroyNow{ false };

    void onUpdate(float) override
    {
        if (!done)
        {
            done = true;
            holder = spawn(prefab, entity(), Transform{ .location = { 1.0f, 2.0f, 3.0f } });
            REQUIRE(holder);
            holder.get<Transform>().location.x = 5.0f;
            scriptOf<Dimmer>(world(), memberOf(world(), holder, lampId)).level = 0.5f;
            emit(Spawned{ holder });
        }
        if (destroyNow)
        {
            holder.destroy();
            destroyNow = false;
        }
    }
};

// Keeps what the Spawned events name
struct Finder : Script
{
    std::vector<Entity> found;

    void onUpdate(float) override
    {
        for (const auto& event : events<Spawned>())
            found.push_back(event.holder);
    }
};

// A script whose spawn the test calls as the script itself would
struct Exposed : Script
{
    using Script::spawn;
};

auto prefabText() -> std::string
{
    return std::format(R"({{
  "type": "Scene",
  "id": "{:016x}",
  "version": 1,
  "types": {{ "Dimmer": 1, "Sensor": 1, "Transform": 1 }},
  "entities": [
    {{ "id": "{:016x}", "name": "Lamp", "components": {{ "Sensor": {{ "target": "{:016x}" }} }}, "scripts": [{{ "Dimmer": {{ "level": 0.25 }} }}] }},
    {{ "id": "{:016x}", "name": "Gate" }}
  ]
}}
)",
        prefabId, lampId, gateId, gateId);
}

struct Fixture
{
    Fixture()
    {
        REQUIRE(aegis::world::registerComponents(types).has_value());
        REQUIRE(aegis::serialize::registerComponents(types).has_value());
        REQUIRE(aegis::scripting::registerScript<PrefabSpawner>(types, "PrefabSpawner")->field("prefab", &PrefabSpawner::prefab).status());
        REQUIRE(aegis::scripting::registerScript<Finder>(types, "Finder"));
        REQUIRE(aegis::scripting::registerScript<Exposed>(types, "Exposed"));
        REQUIRE(aegis::scripting::registerScript<Dimmer>(types, "Dimmer")->field("level", &Dimmer::level).status());
        REQUIRE(aegis::world::registerComponent<Sensor>(types, "Sensor")->field("target", &Sensor::target).status());

        auto parsed = aegis::serialize::parseScene(prefabText(), types);
        REQUIRE(parsed.has_value());
        spawner.add(AssetRef<Scene>::ready(AssetId{ prefabId }, std::make_shared<Scene>(std::move(*parsed))));

        world.addSystem<aegis::scripting::ScriptSystem>();
        world.registry().setContext<aegis::scripting::Spawner>(spawner);

        auto& registry = world.registry();
        spawnerEntity = registry.create("Spawner");
        REQUIRE(aegis::scripting::attachScript(registry, types, spawnerEntity, "PrefabSpawner"));
        finderEntity = registry.create("Finder");
        REQUIRE(aegis::scripting::attachScript(registry, types, finderEntity, "Finder"));

        // The prefab comes from the script's registered field, as a scene file sets it
        auto& script = scriptOf<PrefabSpawner>(registry, spawnerEntity);
        const auto* type = types.find("PrefabSpawner");
        REQUIRE(type);
        REQUIRE(type->setText(&script, "prefab", std::format("{:016x}", prefabId)));
        REQUIRE(script.prefab.id() == AssetId{ prefabId });
    }

    // An Exposed on the Finder's entity
    auto expose() -> const Exposed&
    {
        const auto script = aegis::scripting::attachScript(world.registry(), types, finderEntity, "Exposed");
        REQUIRE(script);
        return static_cast<const Exposed&>(**script);
    }

    TypeRegistry types;
    SceneSpawner spawner{ types };
    World world;
    Entity spawnerEntity;
    Entity finderEntity;
};
}

TEST_SUITE("scripting::Script spawning")
{
    TEST_CASE("a script spawns its prefab field, the instance exists at once, and another script gets it in the event that announced it")
    {
        Fixture f;
        auto& registry = f.world.registry();

        f.world.update(0.016f); // Spawns and emits
        const auto holder = scriptOf<PrefabSpawner>(registry, f.spawnerEntity).holder;
        REQUIRE(registry.valid(holder));
        CHECK(f.spawner.spawned == 1);
        CHECK(registry.parent(holder) == f.spawnerEntity);
        const auto lamp = memberOf(registry, holder, lampId);
        REQUIRE(lamp);
        CHECK(registry.parent(lamp) == holder);

        f.world.update(0.016f); // The scripts read the event
        CHECK(f.spawner.spawned == 1);
        CHECK(scriptOf<Finder>(registry, f.finderEntity).found == std::vector<Entity>{ holder });
    }

    TEST_CASE("what the spawning hook sets on the instance is there in its scripts' onCreate")
    {
        Fixture f;
        auto& registry = f.world.registry();
        f.world.update(0.016f);
        const auto holder = scriptOf<PrefabSpawner>(registry, f.spawnerEntity).holder;
        const auto& dimmer = scriptOf<Dimmer>(registry, memberOf(registry, holder, lampId));
        CHECK_FALSE(dimmer.createdLevel); // Not in the run of the scripts that spawned it

        f.world.update(0.016f);
        REQUIRE(dimmer.createdLevel);
        CHECK(*dimmer.createdLevel == 0.5f);
        CHECK(dimmer.createdAt == aegis::math::Float3{ 5.0f, 2.0f, 3.0f });
    }

    TEST_CASE("a spawned instance's entities name each other's copies")
    {
        Fixture f;
        auto& registry = f.world.registry();
        f.world.update(0.016f);
        const auto holder = scriptOf<PrefabSpawner>(registry, f.spawnerEntity).holder;
        const auto lamp = memberOf(registry, holder, lampId);
        const auto gate = memberOf(registry, holder, gateId);
        REQUIRE(lamp);
        REQUIRE(gate);
        CHECK(registry.get<Sensor>(lamp).target == aegis::EntityRef{ registry.get<StableId>(gate) });
    }

    TEST_CASE("destroying the holder destroys the instance")
    {
        Fixture f;
        auto& registry = f.world.registry();
        f.world.update(0.016f);
        auto& script = scriptOf<PrefabSpawner>(registry, f.spawnerEntity);
        const auto holder = script.holder;
        const auto lamp = memberOf(registry, holder, lampId);
        REQUIRE(lamp);

        script.destroyNow = true;
        f.world.update(0.016f); // Asks
        CHECK(registry.valid(holder));
        f.world.update(0.016f); // Destroys
        CHECK_FALSE(registry.valid(holder));
        CHECK_FALSE(registry.valid(lamp));
        CHECK(registry.valid(f.spawnerEntity));
        CHECK(f.spawner.spawned == 1);
    }

    TEST_CASE("spawning without a parent gives a root entity, and below one that is gone or without a Spawner nothing")
    {
        Fixture f;
        auto& registry = f.world.registry();
        const auto gone = registry.create("Gone");
        registry.destroy(gone);
        const auto before = registry.entityCount();
        const auto& script = f.expose();

        const test_support::LogCapture log;
        CHECK_FALSE(script.spawn(AssetId{ prefabId }, aegis::Entity{ registry, gone }));
        CHECK(log.mentions("its parent is not alive"));
        registry.eraseContext<aegis::scripting::Spawner>();
        CHECK_FALSE(script.spawn(AssetId{ prefabId }));
        CHECK(log.mentions("the world has no spawner"));
        CHECK(registry.entityCount() == before);

        registry.setContext<aegis::scripting::Spawner>(f.spawner);
        const auto holder = script.spawn(AssetId{ prefabId });
        REQUIRE(holder);
        CHECK_FALSE(registry.parent(holder));
        CHECK(registry.entityCount() == before + 3); // The holder, the lamp and the gate
        CHECK(log.warnings.size() == 2);
    }

    TEST_CASE("spawning a scene that is still loading gives its holder at once, and its entities once it has loaded")
    {
        Fixture f;
        auto& registry = f.world.registry();
        constexpr AssetId pendingId{ 0xdd };
        const auto slot = std::make_shared<aegis::assets::AssetSlot<Scene>>();
        f.spawner.add(AssetRef<Scene>{ pendingId, slot });
        const auto& script = f.expose();

        const auto holder = script.spawn(pendingId, {}, Transform{ .location = { 1.0f, 2.0f, 3.0f } });
        REQUIRE(holder);
        CHECK(registry.has<aegis::serialize::PendingInstance>(holder));
        CHECK(registry.get<Transform>(holder).location == aegis::math::Float3{ 1.0f, 2.0f, 3.0f });
        CHECK_FALSE(memberOf(registry, holder, lampId));

        auto parsed = aegis::serialize::parseScene(prefabText(), f.types);
        REQUIRE(parsed.has_value());
        slot->value = std::make_shared<Scene>(std::move(*parsed));
        slot->state = aegis::assets::AssetState::Ready;
        CHECK(aegis::serialize::placePendingInstances(registry, f.types) == 1);
        const auto lamp = memberOf(registry, holder, lampId);
        REQUIRE(lamp);
        CHECK(registry.parent(lamp) == holder);
    }

    TEST_CASE("serialize::instantiate refuses a holder ID already in use")
    {
        Fixture f;
        auto& registry = f.world.registry();
        const auto taken = registry.get<StableId>(f.finderEntity).value;
        auto parsed = aegis::serialize::parseScene(prefabText(), f.types);
        REQUIRE(parsed.has_value());
        const auto scene = AssetRef<Scene>::ready(AssetId{ prefabId }, std::make_shared<Scene>(std::move(*parsed)));
        const auto count = registry.entityCount();
        const auto holder = aegis::serialize::instantiate(registry, f.types, scene, {}, {}, taken);
        REQUIRE_FALSE(holder);
        CHECK(holder.error().code == aegis::serialize::ErrorCode::DuplicateEntity);
        CHECK(registry.entityCount() == count);
    }
}
