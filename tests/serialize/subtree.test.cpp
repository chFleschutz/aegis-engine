#include <doctest/doctest.h>

import std;
import aegis.assets.data;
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
using aegis::reflect::TypeRegistry;
using aegis::serialize::deriveEntityId;
using aegis::serialize::EntityIds;
using aegis::serialize::ErrorCode;
using aegis::serialize::Scene;
using aegis::serialize::SceneInstance;
using aegis::world::Entity;
using aegis::world::Registry;

constexpr std::uint64_t propId = 0x00000000000000bb;
constexpr std::uint64_t snapshotId = 0x00000000000000ee;

constexpr std::uint64_t rootId = 0x1c5e09b7f3a8d264;
constexpr std::uint64_t lampId = 0x2d6f1ac804b9e375;
constexpr std::uint64_t bulbId = 0x7a21e4c90d3b5f86;
constexpr std::uint64_t crateId = 0x3b0f5e2a9c1d4e77;
constexpr std::uint64_t floorId = 0x4c1a6f3b0d2e5f88;

// A game's script
class Spinner : public aegis::scripting::Script
{
public:
    float speed{ 1.0f };
};

// A game's component that names another entity
struct Sensor
{
    aegis::EntityRef target;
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
    auto spinner = aegis::scripting::registerScript<Spinner>(types, "Spinner");
    REQUIRE(spinner.has_value());
    REQUIRE(spinner->field("speed", &Spinner::speed).status().has_value());
    auto sensor = aegis::world::registerComponent<Sensor>(types, "Sensor");
    REQUIRE(sensor.has_value());
    REQUIRE(sensor->field("target", &Sensor::target).status().has_value());
    auto opener = aegis::scripting::registerScript<Opener>(types, "Opener");
    REQUIRE(opener.has_value());
    REQUIRE(opener->field("gate", &Opener::gate).status().has_value());
}

auto entity(Registry& registry, std::uint64_t id) -> Entity
{
    const Entity found = registry.find(aegis::StableId{ id });
    REQUIRE(found);
    return found;
}

auto idOf(Registry& registry, Entity entity) -> std::uint64_t
{
    return registry.get<aegis::StableId>(entity).value;
}

auto children(Registry& registry, Entity parent) -> std::vector<std::uint64_t>
{
    std::vector<std::uint64_t> result;
    for (Entity child = registry.get<aegis::Children>(parent).first; child; child = registry.get<aegis::Siblings>(child).next)
        result.push_back(idOf(registry, child));
    return result;
}

auto ids(Registry& registry) -> std::set<std::uint64_t>
{
    std::set<std::uint64_t> result;
    for (const auto handle : registry.view<aegis::StableId>())
        result.insert(idOf(registry, Entity{ handle }));
    return result;
}

// Root -> Floor, Lamp -> (Bulb with a script, Crate): the lamp is captured, the floor is its sibling
auto buildWorld(Registry& registry, const TypeRegistry& types) -> void
{
    const Entity root = registry.createWithId(rootId, "Root");
    const Entity floor = registry.createWithId(floorId, "Floor");
    const Entity lamp = registry.createWithId(lampId, "Lamp", { 0.0f, 0.0f, 1.5f });
    registry.add<aegis::PointLight>(lamp, math::Float3{ 1.0f, 0.5f, 0.25f }, 200.0f);
    const Entity bulb = registry.createWithId(bulbId, "Bulb");
    registry.add<aegis::DynamicTag>(bulb);
    const Entity crate = registry.createWithId(crateId, "Crate");
    REQUIRE(registry.addChild(root, lamp));
    REQUIRE(registry.addChild(root, floor));
    REQUIRE(registry.addChild(lamp, bulb));
    REQUIRE(registry.addChild(lamp, crate));

    auto spinner = aegis::scripting::attachScript(registry, types, bulb, "Spinner");
    REQUIRE(spinner.has_value());
    static_cast<Spinner*>(*spinner)->speed = 2.5f;
}

auto capture(Registry& registry, const TypeRegistry& types, Entity root) -> Scene
{
    auto scene = aegis::serialize::saveScene(registry, types, root, snapshotId);
    REQUIRE(scene.has_value());
    return std::move(*scene);
}

// The scene `id` with one entity, whose ID is 1
auto propScene(const TypeRegistry& types) -> AssetRef<Scene>
{
    auto scene = aegis::serialize::parseScene(R"({
  "type": "Scene", "id": "00000000000000bb", "version": 1, "types": { "Transform": 1 },
  "entities": [{ "id": "0000000000000001", "name": "Prop" }]
})",
        types);
    REQUIRE(scene.has_value());
    return AssetRef<Scene>::ready(AssetId{ propId }, std::make_shared<Scene>(std::move(*scene)));
}

// Hands `prop` to the instances that name it, as the asset library does
auto prepareWith(const AssetRef<Scene>& prop) -> aegis::serialize::PrepareComponent
{
    return [prop](const aegis::reflect::TypeInfo& type, void* component) {
        if (type.type != typeid(SceneInstance))
            return;
        auto& instance = *static_cast<SceneInstance*>(component);
        if (instance.scene.id().value == propId)
            instance.scene = prop;
    };
}

// The StableId the Sensor of the entity `id` names
auto targetOf(Registry& registry, std::uint64_t id) -> std::uint64_t
{
    return registry.get<Sensor>(entity(registry, id)).target.id.value;
}

// The scene `id` (an asset, handed to the instances that name it by `prepare`)
auto readyScene(const TypeRegistry& types, std::uint64_t id, std::string_view entities) -> AssetRef<Scene>
{
    auto scene = aegis::serialize::parseScene(std::format(R"({{
  "type": "Scene", "id": "{:016x}", "version": 1, "types": {{ "SceneInstance": 1, "Sensor": 1, "Transform": 1 }},
  "entities": [{}]
}})",
                                                  id, entities),
        types);
    REQUIRE(scene.has_value());
    return AssetRef<Scene>::ready(AssetId{ id }, std::make_shared<Scene>(std::move(*scene)));
}

// Hands each of `scenes` to the instances that name it, as the asset library does
auto prepareScenes(std::vector<AssetRef<Scene>> scenes) -> aegis::serialize::PrepareComponent
{
    return [scenes = std::move(scenes)](const aegis::reflect::TypeInfo& type, void* component) {
        if (type.type != typeid(SceneInstance))
            return;
        auto& instance = *static_cast<SceneInstance*>(component);
        for (const auto& scene : scenes)
        {
            if (instance.scene.id() == scene.id())
                instance.scene = scene;
        }
    };
}
}

TEST_SUITE("serialize::scene subtrees")
{
    TEST_CASE("captures an entity and its descendants with the entity as the root")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        buildWorld(registry, types);

        const Scene scene = capture(registry, types, entity(registry, lampId));
        CHECK(scene.id == snapshotId);
        REQUIRE(scene.entities.size() == 3);
        std::set<std::uint64_t> captured;
        for (const auto& saved : scene.entities)
            captured.insert(saved.id);
        CHECK(captured == std::set<std::uint64_t>{ lampId, bulbId, crateId });
        CHECK(std::ranges::is_sorted(scene.entities, {}, &aegis::serialize::SceneEntity::id));
    }

    TEST_CASE("restores a destroyed subtree with its IDs, components, scripts and place")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        buildWorld(registry, types);
        const Scene scene = capture(registry, types, entity(registry, lampId));
        const std::string before = aegis::serialize::writeScene(scene).value();

        registry.destroySubtree(entity(registry, lampId));
        CHECK(ids(registry) == std::set<std::uint64_t>{ rootId, floorId });

        const Entity root = entity(registry, rootId);
        auto lamp = aegis::serialize::instantiate(registry, types, scene, root, 0, EntityIds::Keep);
        REQUIRE(lamp.has_value());
        CHECK(idOf(registry, *lamp) == lampId);
        CHECK(children(registry, root) == std::vector<std::uint64_t>{ lampId, floorId });
        CHECK(children(registry, *lamp) == std::vector<std::uint64_t>{ bulbId, crateId });
        CHECK(registry.get<aegis::PointLight>(*lamp).intensity == 200.0f);
        CHECK(registry.get<aegis::Transform>(*lamp).location.z == 1.5f);

        const Entity bulb = entity(registry, bulbId);
        CHECK(registry.has<aegis::DynamicTag>(bulb));
        REQUIRE(registry.has<aegis::scripting::Scripts>(bulb));
        const auto& entries = registry.get<aegis::scripting::Scripts>(bulb).entries;
        REQUIRE(entries.size() == 1);
        CHECK(static_cast<Spinner*>(entries[0].script.get())->speed == 2.5f);

        CHECK(aegis::serialize::writeScene(capture(registry, types, *lamp)).value() == before);
    }

    TEST_CASE("gives every copy new IDs and its own entities")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        buildWorld(registry, types);
        const Scene scene = capture(registry, types, entity(registry, lampId));
        const Entity root = entity(registry, rootId);

        auto first = aegis::serialize::instantiate(registry, types, scene, root, 99, EntityIds::New);
        auto second = aegis::serialize::instantiate(registry, types, scene, root, 99, EntityIds::New);
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());
        CHECK(registry.entityCount() == 11);

        std::set<std::uint64_t> seen{ rootId, floorId, lampId, bulbId, crateId };
        for (const Entity copy : { *first, *second })
        {
            CHECK(registry.get<aegis::Parent>(copy).entity == root);
            CHECK(registry.get<aegis::Name>(copy).name == "Lamp");
            const auto copyChildren = children(registry, copy);
            REQUIRE(copyChildren.size() == 2);
            CHECK(registry.get<aegis::Name>(entity(registry, copyChildren[0])).name == "Bulb");
            CHECK(registry.get<aegis::Name>(entity(registry, copyChildren[1])).name == "Crate");
            for (const std::uint64_t id : { idOf(registry, copy), copyChildren[0], copyChildren[1] })
                CHECK(seen.insert(id).second);
        }
        CHECK(children(registry, root) == std::vector<std::uint64_t>{ lampId, floorId, idOf(registry, *first), idOf(registry, *second) });

        // Changing one copy leaves the other and the original alone
        registry.get<aegis::PointLight>(*first).intensity = 5.0f;
        CHECK(registry.get<aegis::PointLight>(*second).intensity == 200.0f);
        CHECK(registry.get<aegis::PointLight>(entity(registry, lampId)).intensity == 200.0f);
        CHECK(children(registry, entity(registry, lampId)) == std::vector<std::uint64_t>{ bulbId, crateId });
    }

    TEST_CASE("inserts the root at the sibling index")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        buildWorld(registry, types);
        const Scene scene = capture(registry, types, entity(registry, lampId));
        const Entity root = entity(registry, rootId);

        auto middle = aegis::serialize::instantiate(registry, types, scene, root, 1, EntityIds::New);
        REQUIRE(middle.has_value());
        CHECK(children(registry, root) == std::vector<std::uint64_t>{ lampId, idOf(registry, *middle), floorId });

        auto unparented = aegis::serialize::instantiate(registry, types, scene, Entity{}, 0, EntityIds::New);
        REQUIRE(unparented.has_value());
        CHECK_FALSE(registry.get<aegis::Parent>(*unparented).entity);
    }

    TEST_CASE("recreates the instance of a holder in the subtree")
    {
        TypeRegistry types;
        registerTypes(types);
        const AssetRef<Scene> prop = propScene(types);
        Registry registry;
        buildWorld(registry, types);
        auto holder = aegis::serialize::instantiate(registry, types, prop, entity(registry, lampId), prepareWith(prop));
        REQUIRE(holder.has_value());
        const std::uint64_t holderId = idOf(registry, *holder);

        // The instance's entity is left out: the holder recreates it
        const Scene scene = capture(registry, types, entity(registry, lampId));
        CHECK(scene.entities.size() == 4);
        CHECK_FALSE(std::ranges::contains(scene.entities, deriveEntityId(holderId, 1), &aegis::serialize::SceneEntity::id));

        registry.destroySubtree(entity(registry, lampId));
        CHECK(ids(registry) == std::set<std::uint64_t>{ rootId, floorId });
        auto restored = aegis::serialize::instantiate(registry, types, scene, entity(registry, rootId), 0, EntityIds::Keep, prepareWith(prop));
        REQUIRE(restored.has_value());
        const Entity member = entity(registry, deriveEntityId(holderId, 1));
        CHECK(registry.get<aegis::Parent>(member).entity == entity(registry, holderId));
        CHECK(registry.get<aegis::serialize::InstanceMember>(member).holder == holderId);

        // A copy's holder has a new ID, so its instance's entities do too
        auto copy = aegis::serialize::instantiate(registry, types, scene, entity(registry, rootId), 99, EntityIds::New, prepareWith(prop));
        REQUIRE(copy.has_value());
        CHECK(registry.entityCount() == 2 + 2 * 5);
    }

    TEST_CASE("rejects a subtree inside a scene instance")
    {
        TypeRegistry types;
        registerTypes(types);
        const AssetRef<Scene> prop = propScene(types);
        Registry registry;
        auto holder = aegis::serialize::instantiate(registry, types, prop, Entity{}, prepareWith(prop));
        REQUIRE(holder.has_value());

        const Entity member = entity(registry, deriveEntityId(idOf(registry, *holder), 1));
        auto scene = aegis::serialize::saveScene(registry, types, member, snapshotId);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("creates nothing when an ID it keeps is in use")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        buildWorld(registry, types);
        const Scene scene = capture(registry, types, entity(registry, lampId));
        registry.destroyKeepingChildren(entity(registry, crateId));

        auto restored = aegis::serialize::instantiate(registry, types, scene, Entity{}, 0, EntityIds::Keep);
        REQUIRE_FALSE(restored.has_value());
        CHECK(restored.error().code == ErrorCode::DuplicateEntity);
        CHECK(ids(registry) == std::set<std::uint64_t>{ rootId, floorId, lampId, bulbId });
    }

    TEST_CASE("round-trips two subtrees through a subtrees document")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        buildWorld(registry, types);
        // As the editor copies them: the ID of a subtree is zero
        auto lamp = aegis::serialize::saveScene(registry, types, entity(registry, lampId), 0);
        auto floor = aegis::serialize::saveScene(registry, types, entity(registry, floorId), 0);
        REQUIRE(lamp.has_value());
        REQUIRE(floor.has_value());
        const std::vector<Scene> copied{ std::move(*lamp), std::move(*floor) };
        const std::string text = aegis::serialize::writeSubtrees(copied);

        auto parsed = aegis::serialize::parseSubtrees(text, types);
        REQUIRE(parsed.has_value());
        REQUIRE(parsed->size() == 2);
        CHECK((*parsed)[0].id == 0);
        CHECK((*parsed)[0].entities.size() == 3);
        CHECK((*parsed)[1].entities.size() == 1);
        CHECK(aegis::serialize::writeSubtrees(*parsed) == text);

        // A pasted copy is the original's
        auto copy = aegis::serialize::instantiate(registry, types, (*parsed)[0], Entity{}, 0, EntityIds::New);
        REQUIRE(copy.has_value());
        CHECK(registry.get<aegis::PointLight>(*copy).intensity == 200.0f);
        CHECK(children(registry, *copy).size() == 2);
    }

    TEST_CASE("rejects a scene file and text that is not JSON as subtrees")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        buildWorld(registry, types);
        auto world = aegis::serialize::saveScene(registry, types, snapshotId);
        REQUIRE(world.has_value());

        auto scene = aegis::serialize::parseSubtrees(aegis::serialize::writeScene(*world).value(), types);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::WrongType);

        auto text = aegis::serialize::parseSubtrees("Lamp", types);
        REQUIRE_FALSE(text.has_value());
        CHECK(text.error().code == ErrorCode::Syntax);
    }

    TEST_CASE("rejects subtrees with more than one root")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        buildWorld(registry, types);
        auto world = aegis::serialize::saveScene(registry, types, snapshotId);
        REQUIRE(world.has_value());
        std::erase_if(world->entities, [](const auto& saved) { return saved.id == rootId; });

        auto parsed = aegis::serialize::parseSubtrees(aegis::serialize::writeSubtrees(std::span{ &*world, 1 }), types);
        REQUIRE_FALSE(parsed.has_value());
        CHECK(parsed.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("rejects a scene with more than one root")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        buildWorld(registry, types);
        auto world = aegis::serialize::saveScene(registry, types, snapshotId);
        REQUIRE(world.has_value());
        registry.destroySubtree(entity(registry, rootId));

        // The whole world has one root; without it, the floor and the lamp are two
        std::erase_if(world->entities, [](const auto& saved) { return saved.id == rootId; });
        auto restored = aegis::serialize::instantiate(registry, types, *world, Entity{}, 0, EntityIds::Keep);
        REQUIRE_FALSE(restored.has_value());
        CHECK(restored.error().code == ErrorCode::InvalidData);
        CHECK(registry.entityCount() == 0);
    }
}

TEST_SUITE("serialize::renameSubtrees")
{
    constexpr std::uint64_t sensorId = 0x51;
    constexpr std::uint64_t gateId = 0x52;
    constexpr std::uint64_t otherId = 0x53;

    // A sensor and its gate, each its own root, naming each other and another entity: as two selected roots
    auto buildPair(Registry & registry, const TypeRegistry& types) -> std::vector<Scene>
    {
        const Entity sensor = registry.createWithId(sensorId, "Sensor");
        const Entity gate = registry.createWithId(gateId, "Gate");
        registry.createWithId(otherId, "Other");
        registry.add<Sensor>(sensor, aegis::EntityRef{ aegis::StableId{ gateId } });
        registry.add<Sensor>(gate, aegis::EntityRef{ aegis::StableId{ otherId } });
        auto opener = aegis::scripting::attachScript(registry, types, sensor, "Opener");
        REQUIRE(opener.has_value());
        static_cast<Opener*>(*opener)->gate = aegis::EntityRef{ aegis::StableId{ gateId } };
        return { capture(registry, types, sensor), capture(registry, types, gate) };
    }

    // Instantiates `subtrees` as they are
    auto place(Registry & registry, const TypeRegistry& types, std::span<const Scene> subtrees, const aegis::serialize::PrepareComponent& prepare = {})
        -> std::vector<std::uint64_t>
    {
        std::vector<std::uint64_t> roots;
        for (const Scene& subtree : subtrees)
        {
            auto root = aegis::serialize::instantiate(registry, types, subtree, Entity{}, 0, EntityIds::Keep, prepare);
            REQUIRE(root.has_value());
            roots.push_back(idOf(registry, *root));
        }
        return roots;
    }

    TEST_CASE("gives subtrees one set of new IDs, so the references between them name the copies")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        const auto subtrees = buildPair(registry, types);

        const auto renamed = aegis::serialize::renameSubtrees(subtrees, registry, EntityIds::New);
        const auto copies = place(registry, types, renamed);
        CHECK(copies[0] != sensorId);
        CHECK(copies[1] != gateId);
        CHECK(targetOf(registry, copies[0]) == copies[1]);
        CHECK(static_cast<Opener*>(registry.get<aegis::scripting::Scripts>(entity(registry, copies[0])).entries[0].object)->gate.id.value == copies[1]);
        // A reference to an entity outside them stays
        CHECK(targetOf(registry, copies[1]) == otherId);
    }

    TEST_CASE("a subtree renamed alone keeps naming the entities outside it")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        const auto subtrees = buildPair(registry, types);

        const auto renamed = aegis::serialize::renameSubtrees(std::span{ subtrees }.first(1), registry, EntityIds::New);
        const auto copies = place(registry, types, renamed);
        CHECK(targetOf(registry, copies[0]) == gateId);
    }

    TEST_CASE("NewIfUsed keeps the IDs no entity has and renames the others")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        const auto subtrees = buildPair(registry, types);
        registry.destroyKeepingChildren(entity(registry, gateId));

        const auto renamed = aegis::serialize::renameSubtrees(subtrees, registry, EntityIds::NewIfUsed);
        const auto copies = place(registry, types, renamed);
        CHECK(copies[0] != sensorId);
        CHECK(copies[1] == gateId);
        CHECK(targetOf(registry, copies[0]) == gateId);
        CHECK(targetOf(registry, sensorId) == gateId);
    }

    TEST_CASE("Keep changes nothing")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        const auto subtrees = buildPair(registry, types);

        const auto renamed = aegis::serialize::renameSubtrees(subtrees, registry, EntityIds::Keep);
        REQUIRE(renamed.size() == 2);
        CHECK(aegis::serialize::writeScene(renamed[0]).value() == aegis::serialize::writeScene(subtrees[0]).value());
        CHECK(aegis::serialize::writeScene(renamed[1]).value() == aegis::serialize::writeScene(subtrees[1]).value());
    }

    TEST_CASE("a copied holder whose override names one of its members names its own member")
    {
        TypeRegistry types;
        registerTypes(types);
        // Two entities; the second names nothing in the scene
        const auto pair = readyScene(types, 0xb1, R"({ "id": "0000000000000001", "name": "A", "components": { "Sensor": { "target": "0000000000000002" } } },
            { "id": "0000000000000002", "name": "B", "components": { "Sensor": {} } })");
        const auto prepare = prepareScenes({ pair });
        Registry registry;
        auto holder = aegis::serialize::instantiate(registry, types, pair, Entity{}, prepare);
        REQUIRE(holder.has_value());
        const std::uint64_t holderId = idOf(registry, *holder);
        registry.get<SceneInstance>(*holder).setOverride({ .entity = 2, .component = "Sensor", .field = "target", .value = deriveEntityId(holderId, 1) });

        const std::array subtrees{ capture(registry, types, *holder) };
        const auto renamed = aegis::serialize::renameSubtrees(subtrees, registry, EntityIds::New);
        const auto copies = place(registry, types, renamed, prepare);
        const std::uint64_t copyId = copies[0];
        CHECK(copyId != holderId);
        CHECK(targetOf(registry, deriveEntityId(copyId, 2)) == deriveEntityId(copyId, 1));
        CHECK(registry.get<SceneInstance>(entity(registry, copyId)).findOverride(2, "Sensor", "target")->value == aegis::reflect::Value{ deriveEntityId(copyId, 1) });
        CHECK(targetOf(registry, deriveEntityId(copyId, 1)) == deriveEntityId(copyId, 2));
        // The original is untouched
        CHECK(registry.get<SceneInstance>(*holder).findOverride(2, "Sensor", "target")->value == aegis::reflect::Value{ deriveEntityId(holderId, 1) });
    }

    TEST_CASE("a reference to a member of a nested instance in a copied subtree names the copy's member")
    {
        TypeRegistry types;
        registerTypes(types);
        const auto pair = readyScene(types, 0xb1, R"({ "id": "0000000000000001", "name": "A" })");
        const auto outer = readyScene(types, 0xb2, R"({ "id": "0000000000000005", "name": "N", "components": { "SceneInstance": { "scene": "00000000000000b1" } } })");
        const auto prepare = prepareScenes({ pair, outer });
        Registry registry;
        const Entity group = registry.createWithId(0x60, "Group");
        auto holder = aegis::serialize::instantiate(registry, types, outer, group, prepare);
        REQUIRE(holder.has_value());
        const std::uint64_t holderId = idOf(registry, *holder);
        const std::uint64_t memberId = deriveEntityId(deriveEntityId(holderId, 5), 1);
        REQUIRE(registry.find(aegis::StableId{ memberId }));
        const Entity watcher = registry.createWithId(0x61, "Watcher");
        registry.add<Sensor>(watcher, aegis::EntityRef{ aegis::StableId{ memberId } });
        REQUIRE(registry.addChild(group, watcher));

        const std::array subtrees{ capture(registry, types, group) };
        const auto renamed = aegis::serialize::renameSubtrees(subtrees, registry, EntityIds::New);
        place(registry, types, renamed, prepare);
        const auto copy = std::ranges::find(renamed[0].entities, std::string{ "Watcher" }, &aegis::serialize::SceneEntity::name);
        REQUIRE(copy != renamed[0].entities.end());
        const std::uint64_t target = targetOf(registry, copy->id);
        CHECK(target != memberId);
        // The copy's holder is the copied group's other child
        const auto groupCopy = std::ranges::find(renamed[0].entities, std::string{ "Group" }, &aegis::serialize::SceneEntity::name);
        REQUIRE(groupCopy != renamed[0].entities.end());
        const auto holderCopy = std::ranges::find_if(groupCopy->children, [&](std::uint64_t child) { return child != copy->id; });
        REQUIRE(holderCopy != groupCopy->children.end());
        CHECK(target == deriveEntityId(deriveEntityId(*holderCopy, 5), 1));
        CHECK(registry.find(aegis::StableId{ target }));
    }
}
