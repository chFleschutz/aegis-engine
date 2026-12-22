#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.core;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

namespace
{
using aegis::assets::AssetId;
using aegis::assets::AssetRef;
using aegis::reflect::TypeRegistry;
using aegis::serialize::deriveEntityId;
using aegis::serialize::ErrorCode;
using aegis::serialize::Scene;
using aegis::serialize::SceneInstance;
using aegis::world::Entity;
using aegis::world::Registry;

constexpr std::uint64_t levelId = 0x00000000000000aa;
constexpr std::uint64_t propId = 0x00000000000000bb;
constexpr std::uint64_t lampId = 0x00000000000000cc;

// A game's component that names other entities
struct Sensor
{
    aegis::EntityRef target;
    aegis::EntityRef other;
};

// A game's script that names another entity
class Opener : public aegis::scripting::Script
{
public:
    aegis::EntityRef gate;
};

auto registerTypes(TypeRegistry& types) -> void
{
    REQUIRE(aegis::world::registerComponents(types).has_value());
    REQUIRE(aegis::serialize::registerComponents(types).has_value());
    auto sensor = aegis::world::registerComponent<Sensor>(types, "Sensor");
    REQUIRE(sensor.has_value());
    REQUIRE(sensor->field("target", &Sensor::target).field("other", &Sensor::other).status().has_value());
    auto opener = aegis::scripting::registerScript<Opener>(types, "Opener");
    REQUIRE(opener.has_value());
    REQUIRE(opener->field("gate", &Opener::gate).status().has_value());
}

// A scene file `id` with `entities` (the text of the entity list)
auto sceneText(std::uint64_t id, std::string_view entities) -> std::string
{
    return std::format(R"({{
  "type": "Scene",
  "id": "{:016x}",
  "version": 1,
  "types": {{ "Opener": 1, "SceneInstance": 1, "Sensor": 1, "Sky": 1, "Transform": 1 }},
  "entities": [
{}
  ]
}}
)",
        id, entities);
}

auto entityText(std::uint64_t id, std::string_view rest = {}) -> std::string
{
    return std::format(R"(    {{ "id": "{:016x}", "name": "E"{} }},)", id, rest);
}

// An entity holding an instance of the scene `scene`
auto holderText(std::uint64_t id, std::uint64_t scene, std::string_view rest = {}) -> std::string
{
    return entityText(id, std::format(R"(, "components": {{ "SceneInstance": {{ "scene": "{:016x}" }} }}{})", scene, rest));
}

// The scene files of a test, parsed, which `prepare` hands to the instances that name them as the asset
// library does
class Scenes
{
public:
    explicit Scenes(const TypeRegistry& types) :
        m_types{ types }
    {
    }

    auto add(std::uint64_t id, std::string_view entities) -> const Scene&
    {
        auto scene = aegis::serialize::parseScene(sceneText(id, entities), m_types);
        REQUIRE(scene.has_value());
        auto shared = std::make_shared<Scene>(std::move(*scene));
        m_refs.insert_or_assign(id, AssetRef<Scene>::ready(AssetId{ id }, shared));
        return *shared;
    }

    auto ref(std::uint64_t id) const -> AssetRef<Scene> { return m_refs.at(id); }

    // A scene still loading, as a request in the background gives it: its slot is pending until publish
    auto addPending(std::uint64_t id) -> void
    {
        m_refs.insert_or_assign(id, AssetRef<Scene>{ AssetId{ id }, std::make_shared<aegis::assets::AssetSlot<Scene>>() });
    }

    // Puts the scene file `id` with `entities` into its pending slot, ready
    auto publish(std::uint64_t id, std::string_view entities) -> void
    {
        auto scene = aegis::serialize::parseScene(sceneText(id, entities), m_types);
        REQUIRE(scene.has_value());
        auto& slot = *m_refs.at(id).slot();
        slot.value = std::make_shared<Scene>(std::move(*scene));
        slot.state = aegis::assets::AssetState::Ready;
    }

    // Fails the pending slot of `id`, with no fallback
    auto fail(std::uint64_t id) -> void
    {
        auto& slot = *m_refs.at(id).slot();
        slot.state = aegis::assets::AssetState::Failed;
        slot.message = "broken";
    }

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

auto ids(Registry& registry) -> std::set<std::uint64_t>
{
    std::set<std::uint64_t> result;
    for (const auto handle : registry.view<aegis::StableId>())
        result.insert(registry.get<aegis::StableId>(Entity{ handle }).value);
    return result;
}

auto entity(Registry& registry, std::uint64_t id) -> Entity
{
    const Entity found = registry.find(aegis::StableId{ id });
    REQUIRE(found);
    return found;
}

// Saves `registry` as the scene `id` and reads the file back
auto roundTrip(Registry& registry, const TypeRegistry& types, std::uint64_t id) -> Scene
{
    auto saved = aegis::serialize::saveScene(registry, types, id);
    REQUIRE(saved.has_value());
    auto read = aegis::serialize::parseScene(aegis::serialize::writeScene(*saved).value(), types);
    REQUIRE(read.has_value());
    return std::move(*read);
}
}

TEST_SUITE("serialize::deriveEntityId")
{
    // Saved games and overrides name instance entities by these IDs: a change here breaks them
    TEST_CASE("gives the pinned XXH3-64 of both IDs as little-endian bytes")
    {
        CHECK(deriveEntityId(0x0000000000000001, 0x0000000000000001) == 0x6ca7f978e15828a6);
        CHECK(deriveEntityId(0x1c5e09b7f3a8d264, 0x7a21e4c90d3b5f86) == 0x80d62ee16e29c7bd);
        CHECK(deriveEntityId(0x7a21e4c90d3b5f86, 0x1c5e09b7f3a8d264) == 0xc172bc9ea8851b07);
    }

    TEST_CASE("chains for nested instances")
    {
        CHECK(deriveEntityId(deriveEntityId(0x1c5e09b7f3a8d264, 0x3b0f5e2a9c1d4e77), 0x7a21e4c90d3b5f86) == 0x040e953777708e63);
    }
}

TEST_SUITE("serialize::scene instances")
{
    TEST_CASE("gives each instance of a scene its own derived IDs")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, entityText(1, R"(, "children": ["0000000000000002"])") + "\n" + entityText(2));

        Registry registry;
        auto first = aegis::serialize::instantiate(registry, types, scenes.ref(propId), Entity{}, scenes.prepare());
        auto second = aegis::serialize::instantiate(registry, types, scenes.ref(propId), Entity{}, scenes.prepare());
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());
        CHECK(registry.entityCount() == 6);

        for (const Entity holder : { *first, *second })
        {
            const std::uint64_t holderId = registry.get<aegis::StableId>(holder).value;
            const Entity root = entity(registry, deriveEntityId(holderId, 1));
            const Entity child = entity(registry, deriveEntityId(holderId, 2));
            CHECK(registry.get<aegis::Parent>(root).entity == holder);
            CHECK(registry.get<aegis::Parent>(child).entity == root);
            CHECK(registry.get<aegis::serialize::InstanceMember>(child).holder == holderId);
            CHECK(registry.get<SceneInstance>(holder).scene.id().value == propId);
        }
    }

    TEST_CASE("puts an instance under its parent")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, entityText(1));

        Registry registry;
        const Entity parent = registry.create("Parent");
        auto holder = aegis::serialize::instantiate(registry, types, scenes.ref(propId), parent, scenes.prepare());
        REQUIRE(holder.has_value());
        CHECK(registry.get<aegis::Parent>(*holder).entity == parent);
    }

    TEST_CASE("keeps instance entity IDs through save and load")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, entityText(1, R"(, "children": ["0000000000000002"])") + "\n" + entityText(2));
        const Scene& level = scenes.add(levelId, holderText(0x10, propId) + "\n" + holderText(0x20, propId));

        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, level, scenes.prepare()).has_value());
        const auto before = ids(registry);
        CHECK(before == std::set<std::uint64_t>{ 0x10, 0x20, deriveEntityId(0x10, 1), deriveEntityId(0x10, 2), deriveEntityId(0x20, 1), deriveEntityId(0x20, 2) });

        // Only the holders are saved; loading the file recreates their instances with the same IDs
        const Scene saved = roundTrip(registry, types, levelId);
        CHECK(saved.entities.size() == 2);
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, saved, scenes.prepare()).has_value());
        CHECK(ids(loaded) == before);
    }

    TEST_CASE("round-trips a nested instance through a scene file")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(lampId, entityText(3));
        scenes.add(propId, holderText(1, lampId) + "\n" + entityText(2));
        const Scene& level = scenes.add(levelId, holderText(0x10, propId, R"(, "children": ["0000000000000011"])") + "\n" + entityText(0x11));

        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, level, scenes.prepare()).has_value());
        const std::uint64_t propHolder = deriveEntityId(0x10, 1);
        const std::uint64_t bulb = deriveEntityId(propHolder, 3);
        CHECK(ids(registry) == std::set<std::uint64_t>{ 0x10, 0x11, propHolder, deriveEntityId(0x10, 2), bulb });
        CHECK(registry.get<aegis::Parent>(entity(registry, bulb)).entity == entity(registry, propHolder));
        CHECK(registry.get<aegis::serialize::InstanceMember>(entity(registry, bulb)).holder == propHolder);

        // The level's own child comes before the instance's roots
        const Entity holder = entity(registry, 0x10);
        CHECK(registry.get<aegis::Children>(holder).first == entity(registry, 0x11));

        const Scene saved = roundTrip(registry, types, levelId);
        REQUIRE(saved.entities.size() == 2);
        CHECK(saved.entities[0].children == std::vector<std::uint64_t>{ 0x11 });
        CHECK(saved.entities[0].components.front().type->name == "SceneInstance");

        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, saved, scenes.prepare()).has_value());
        CHECK(ids(loaded) == ids(registry));
    }

    TEST_CASE("fails on a scene that holds itself, with the chain")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, holderText(1, lampId));
        scenes.add(lampId, holderText(2, propId));
        const Scene& level = scenes.add(levelId, holderText(0x10, propId));

        Registry registry;
        auto result = aegis::serialize::instantiate(registry, types, level, scenes.prepare());
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == ErrorCode::Cycle);
        CHECK(result.error().message.contains("00000000000000bb -> 00000000000000cc -> 00000000000000bb"));
        CHECK(registry.entityCount() == 0);
    }

    TEST_CASE("fails on a level that holds itself")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        const Scene& level = scenes.add(levelId, holderText(0x10, levelId));

        Registry registry;
        auto result = aegis::serialize::instantiate(registry, types, level, scenes.prepare());
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == ErrorCode::Cycle);
        CHECK(result.error().message.contains("00000000000000aa -> 00000000000000aa"));
        CHECK(registry.entityCount() == 0);
    }

    TEST_CASE("fails on an instance whose scene did not load")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        const Scene& level = scenes.add(levelId, entityText(0x01) + "\n" + holderText(0x10, propId));

        Registry registry;
        auto result = aegis::serialize::instantiate(registry, types, level, scenes.prepare());
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == ErrorCode::MissingScene);
        CHECK(result.error().line == 8); // The holder's
        CHECK(registry.entityCount() == 0);
    }

    TEST_CASE("keeps the world's first singleton and warns about the others")
    {
        std::vector<std::string> warnings;
        aegis::log::setSink([&](const aegis::log::Message& message) {
            if (message.level == aegis::log::Level::Warn)
                warnings.emplace_back(message.text);
        });

        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, entityText(1, R"(, "components": { "Sky": {} })"));
        const Scene& level = scenes.add(levelId, entityText(0x01, R"(, "components": { "Sky": {} })") + "\n" + holderText(0x10, propId));

        Registry registry;
        const bool created = aegis::serialize::instantiate(registry, types, level, scenes.prepare()).has_value();
        aegis::log::setSink({});
        REQUIRE(created);
        CHECK(registry.has<aegis::Sky>(entity(registry, 0x01)));
        CHECK_FALSE(registry.has<aegis::Sky>(entity(registry, deriveEntityId(0x10, 1))));
        REQUIRE(warnings.size() == 1);
        CHECK(warnings.front().contains("Sky"));
    }
}

TEST_SUITE("serialize::scene instance references")
{
    constexpr std::uint64_t innerId = 0x00000000000000dd;
    constexpr std::uint64_t outsideId = 0x0000000000001234; // No entity of any scene

    auto sensorOf(Registry & registry, std::uint64_t id) -> const Sensor&
    {
        return registry.get<Sensor>(entity(registry, id));
    }

    auto targetOf(Registry & registry, std::uint64_t id) -> std::uint64_t
    {
        return sensorOf(registry, id).target.id.value;
    }

    TEST_CASE("an instance's entities name each other's copies, and a value naming anything else stays")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(propId, entityText(1, R"(, "components": { "Sensor": { "target": "0000000000000002", "other": "0000000000001234" } })") + "\n" + entityText(2, R"(, "scripts": [{ "Opener": { "gate": "0000000000000001" } }])"));

        Registry registry;
        for (const std::uint64_t holderId : { 0x10ULL, 0x20ULL })
        {
            REQUIRE(aegis::serialize::instantiate(registry, types, scenes.ref(propId), Entity{}, scenes.prepare(), holderId).has_value());
            CHECK(targetOf(registry, deriveEntityId(holderId, 1)) == deriveEntityId(holderId, 2));
            CHECK(sensorOf(registry, deriveEntityId(holderId, 1)).other.id.value == outsideId);
            const auto& scripts = registry.get<aegis::scripting::Scripts>(entity(registry, deriveEntityId(holderId, 2)));
            CHECK(static_cast<Opener*>(scripts.entries[0].object)->gate.id.value == deriveEntityId(holderId, 1));
        }
    }

    TEST_CASE("a nested instance's entities name each other's copies")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(innerId, entityText(1, R"(, "components": { "Sensor": { "target": "0000000000000002" } })") + "\n" + entityText(2));
        scenes.add(propId, holderText(5, innerId));

        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, scenes.ref(propId), Entity{}, scenes.prepare(), 0x10).has_value());
        const std::uint64_t nestedHolder = deriveEntityId(0x10, 5);
        CHECK(targetOf(registry, deriveEntityId(nestedHolder, 1)) == deriveEntityId(nestedHolder, 2));
    }

    TEST_CASE("a scene naming a member of a nested instance, instanced twice, names each instance's own member")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.add(innerId, entityText(1, R"(, "components": { "Sensor": {} })") + "\n" + entityText(2));
        // The watcher names the nested member 2, and the nested holder's override has member 1 name the watcher
        scenes.add(propId,
            entityText(6, std::format(R"(, "components": {{ "Sensor": {{ "target": "{:016x}" }} }})", deriveEntityId(5, 2))) + "\n" + holderText(5, innerId, R"(, "overrides": { "0000000000000001": { "Sensor": { "target": "0000000000000006" } } })"));

        Registry registry;
        for (const std::uint64_t holderId : { 0x10ULL, 0x20ULL })
        {
            REQUIRE(aegis::serialize::instantiate(registry, types, scenes.ref(propId), Entity{}, scenes.prepare(), holderId).has_value());
            const std::uint64_t nestedHolder = deriveEntityId(holderId, 5);
            CHECK(targetOf(registry, deriveEntityId(holderId, 6)) == deriveEntityId(nestedHolder, 2));
            CHECK(targetOf(registry, deriveEntityId(nestedHolder, 1)) == deriveEntityId(holderId, 6));
            // The nested holder's override is kept in the world's IDs, as an outermost holder's are
            const auto* override = registry.get<SceneInstance>(entity(registry, nestedHolder)).findOverride(1, "Sensor", "target");
            REQUIRE(override);
            CHECK(override->value == aegis::reflect::Value{ deriveEntityId(holderId, 6) });
        }
    }

    TEST_CASE("a world's root scene keeps its references as they are")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        const Scene& level = scenes.add(levelId, entityText(1, R"(, "components": { "Sensor": { "target": "0000000000000002" } })") + "\n" + entityText(2));

        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, level, scenes.prepare()).has_value());
        CHECK(targetOf(registry, 1) == 2);
    }
}

TEST_SUITE("serialize::pending scene instances")
{
    // The warnings logged while it lives
    class Warnings
    {
    public:
        Warnings()
        {
            aegis::log::setSink([this](const aegis::log::Message& message) {
                if (message.level == aegis::log::Level::Warn)
                    m_texts.emplace_back(message.text);
            });
        }
        ~Warnings() { aegis::log::setSink({}); }
        Warnings(const Warnings&) = delete;
        auto operator=(const Warnings&) -> Warnings& = delete;

        [[nodiscard]] auto texts() const -> const std::vector<std::string>& { return m_texts; }

    private:
        std::vector<std::string> m_texts;
    };

    auto childCount(Registry & registry, Entity parent) -> std::size_t
    {
        std::size_t count = 0;
        for (Entity child = registry.get<aegis::Children>(parent).first; child; child = registry.get<aegis::Siblings>(child).next)
            ++count;
        return count;
    }

    TEST_CASE("a holder whose scene is pending is marked and gets its entities once the scene is ready")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.addPending(propId);
        const Scene& level = scenes.add(levelId,
            entityText(0x01) + "\n" + holderText(0x10, propId, R"(, "overrides": { "0000000000000002": { "Transform": { "location": [0, 0, 7] } } })"));

        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, level, scenes.prepare()).has_value());
        const Entity holder = entity(registry, 0x10);
        CHECK(registry.has<aegis::serialize::PendingInstance>(holder));
        CHECK(registry.entityCount() == 2);
        CHECK(aegis::serialize::placePendingInstances(registry, types, scenes.prepare()) == 0); // Still pending
        CHECK(registry.has<aegis::serialize::PendingInstance>(holder));

        scenes.publish(propId, entityText(1, R"(, "children": ["0000000000000002"])") + "\n" + entityText(2));
        CHECK(aegis::serialize::placePendingInstances(registry, types, scenes.prepare()) == 1);
        CHECK_FALSE(registry.has<aegis::serialize::PendingInstance>(holder));
        const Entity root = entity(registry, deriveEntityId(0x10, 1));
        const Entity child = entity(registry, deriveEntityId(0x10, 2));
        CHECK(registry.get<aegis::Parent>(root).entity == holder);
        CHECK(registry.get<aegis::Parent>(child).entity == root);
        CHECK(registry.get<aegis::serialize::InstanceMember>(child).holder == 0x10);
        CHECK(registry.get<aegis::Transform>(child).location.z == doctest::Approx(7.0f)); // The holder's override
        CHECK(aegis::serialize::placePendingInstances(registry, types, scenes.prepare()) == 0);
        CHECK(registry.entityCount() == 4);
    }

    TEST_CASE("entities placed after the world began get their holder's global transform")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.addPending(propId);
        const Scene& level = scenes.add(levelId,
            entityText(0x10, std::format(R"(, "components": {{ "SceneInstance": {{ "scene": "{:016x}" }}, "Transform": {{ "location": [0, 0, 5], "rotation": [0, 0, 0, 1], "scale": [2, 2, 2] }} }})", propId)));

        aegis::world::World world;
        world.addSystem<aegis::world::TransformSystem>();
        REQUIRE(aegis::serialize::instantiate(world.registry(), types, level, scenes.prepare()).has_value());
        world.begin(aegis::world::UpdateMode::Play);
        world.update(0.0f, aegis::world::UpdateMode::Play);

        // Static entities, placed while the world plays (a model file's scene publishing in the background)
        scenes.publish(propId, entityText(1, R"(, "components": { "Transform": { "location": [1, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] } })"));
        REQUIRE(aegis::serialize::placePendingInstances(world.registry(), types, scenes.prepare()) == 1);
        world.update(0.0f, aegis::world::UpdateMode::Play);
        const auto& global = world.registry().get<aegis::GlobalTransform>(entity(world.registry(), deriveEntityId(0x10, 1))).matrix;
        CHECK(global[0, 3] == doctest::Approx(2.0f));
        CHECK(global[2, 3] == doctest::Approx(5.0f));
        CHECK(global[0, 0] == doctest::Approx(2.0f));
    }

    TEST_CASE("an instance of a pending scene gives a marked holder with no entities")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.addPending(propId);

        Registry registry;
        const Entity parent = registry.create("Parent");
        auto holder = aegis::serialize::instantiate(registry, types, scenes.ref(propId), parent, scenes.prepare(), 0x40);
        REQUIRE(holder.has_value());
        CHECK(registry.get<aegis::StableId>(*holder).value == 0x40);
        CHECK(registry.get<aegis::Parent>(*holder).entity == parent);
        CHECK(registry.has<aegis::serialize::PendingInstance>(*holder));
        CHECK(childCount(registry, *holder) == 0);

        scenes.publish(propId, entityText(1));
        CHECK(aegis::serialize::placePendingInstances(registry, types, scenes.prepare()) == 1);
        CHECK(registry.get<aegis::Parent>(entity(registry, deriveEntityId(0x40, 1))).entity == *holder);
    }

    TEST_CASE("saving leaves the mark out, and a copy made while the scene is pending is marked again")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.addPending(propId);
        const Scene& level = scenes.add(levelId, holderText(0x10, propId));

        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, level, scenes.prepare()).has_value());
        const Scene saved = roundTrip(registry, types, levelId);
        REQUIRE(saved.entities.size() == 1);

        Registry copy;
        REQUIRE(aegis::serialize::instantiate(copy, types, saved, scenes.prepare()).has_value());
        CHECK(copy.has<aegis::serialize::PendingInstance>(entity(copy, 0x10)));
        scenes.publish(propId, entityText(1));
        CHECK(aegis::serialize::placePendingInstances(copy, types, scenes.prepare()) == 1);
        CHECK(aegis::serialize::placePendingInstances(registry, types, scenes.prepare()) == 1);
        CHECK(ids(copy) == ids(registry));
    }

    TEST_CASE("a scene that failed leaves its holder empty and unmarked, with a warning")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.addPending(propId);
        const Scene& level = scenes.add(levelId, holderText(0x10, propId));

        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, level, scenes.prepare()).has_value());
        scenes.fail(propId);
        const Warnings warnings;
        CHECK(aegis::serialize::placePendingInstances(registry, types, scenes.prepare()) == 0);
        CHECK_FALSE(registry.has<aegis::serialize::PendingInstance>(entity(registry, 0x10)));
        CHECK(registry.entityCount() == 1);
        REQUIRE(warnings.texts().size() == 1);
        CHECK(warnings.texts().front().contains("broken"));
    }

    TEST_CASE("a holder that names no scene opens empty and unmarked, with a warning, and saves as it was")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        const Scene& level = scenes.add(levelId, entityText(0x01) + "\n" + entityText(0x10, R"(, "components": { "SceneInstance": { "scene": null } })"));

        Registry registry;
        const Warnings warnings;
        REQUIRE(aegis::serialize::instantiate(registry, types, level, scenes.prepare()).has_value());
        CHECK(registry.entityCount() == 2);
        CHECK(registry.has<SceneInstance>(entity(registry, 0x10)));
        CHECK_FALSE(registry.has<aegis::serialize::PendingInstance>(entity(registry, 0x10)));
        REQUIRE(warnings.texts().size() == 1);
        CHECK(warnings.texts().front().contains("0000000000000010 names no scene"));

        auto saved = aegis::serialize::saveScene(registry, types, levelId);
        REQUIRE(saved.has_value());
        CHECK(aegis::serialize::writeScene(*saved).value().contains(R"("scene": null)"));
    }

    TEST_CASE("entities that cannot be created leave their holder empty, with a warning")
    {
        TypeRegistry types;
        registerTypes(types);
        Scenes scenes{ types };
        scenes.addPending(propId);
        const Scene& level = scenes.add(levelId, holderText(0x10, propId));

        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, level, scenes.prepare()).has_value());
        REQUIRE(registry.createWithId(deriveEntityId(0x10, 2), "Taken")); // The second member's ID
        scenes.publish(propId, entityText(1) + "\n" + entityText(2));
        const Warnings warnings;
        CHECK(aegis::serialize::placePendingInstances(registry, types, scenes.prepare()) == 0);
        const Entity holder = entity(registry, 0x10);
        CHECK_FALSE(registry.has<aegis::serialize::PendingInstance>(holder));
        CHECK(childCount(registry, holder) == 0);
        CHECK(registry.entityCount() == 2); // The holder and the taken one: the first member was rolled back
        REQUIRE(warnings.texts().size() == 1);
        CHECK(warnings.texts().front().contains("already has an entity"));
    }
}
