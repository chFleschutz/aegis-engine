#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.editor.core;
import aegis.math;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::Children;
using aegis::Name;
using aegis::Parent;
using aegis::Siblings;
using aegis::StableId;
using aegis::Transform;
using aegis::editor::addComponent;
using aegis::editor::applyEdit;
using aegis::editor::applyEdits;
using aegis::editor::attachScript;
using aegis::editor::componentToText;
using aegis::editor::createEntity;
using aegis::editor::destroyEntities;
using aegis::editor::destroyEntity;
using aegis::editor::detachScript;
using aegis::editor::draggedTransform;
using aegis::editor::DragKind;
using aegis::editor::duplicateEntities;
using aegis::editor::editField;
using aegis::editor::EditSide;
using aegis::editor::EditWorld;
using aegis::editor::instantiateEntity;
using aegis::editor::moveEntity;
using aegis::editor::pasteFields;
using aegis::editor::removeComponent;
using aegis::editor::renameEntity;
using aegis::editor::resetFields;
using aegis::editor::TransformDrag;
using aegis::editor::UndoStack;
using aegis::editor::unpackInstances;
using aegis::reflect::TypeRegistry;
using aegis::world::Entity;
using aegis::world::Registry;
using aegis::world::World;

// A game's own component and scripts: structural undo needs no editor code for them.
struct Health
{
    float value{ 100.0f };
};

struct Patrol : aegis::scripting::Script
{
    float speed{ 1.0f };
};

struct Wander : aegis::scripting::Script
{
    float radius{ 5.0f };
};

// A script that needs two components, registered by the cases that attach it
struct Medic : aegis::scripting::Script
{
    static void describe(auto& type) { type.template needs<Health, aegis::PointLight>(); }
};

// A script that needs an instance's link, which only comes with the instance
struct InstanceWatcher : aegis::scripting::Script
{
    static void describe(auto& type) { type.template needs<Health, aegis::serialize::SceneInstance>(); }
};

// A script that needs a component a world holds one of
struct Stargazer : aegis::scripting::Script
{
    static void describe(auto& type) { type.template needs<Health, aegis::Sky>(); }
};

// A script with a vector field, registered by the case that needs it
struct Drift : aegis::scripting::Script
{
    math::Float3 offset{};
};

// A game's component that names another entity
struct Sensor
{
    aegis::EntityRef target;
};

// A component whose size fields depend on its shape, like a Collider's: switching the shape resets the sizes, and a
// size the shape lacks ignores writes.
enum class Form : std::uint8_t
{
    Square,
    Round,
};

struct Shaped
{
    Form form{ Form::Square };
    float side{ 1.0f };
    float radius{ 0.5f };
};
}

template<>
struct aegis::reflect::EnumNames<Form>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, Form>>({ { "Square", Form::Square }, { "Round", Form::Round } });
};

namespace
{
auto registerShaped(TypeRegistry& types) -> void
{
    auto builder = aegis::world::registerComponent<Shaped>(types, "Shaped");
    REQUIRE(builder.has_value());
    builder
        ->property(
            "shape", [](const Shaped& shaped) { return shaped.form; },
            [](Shaped& shaped, Form form) {
                if (shaped.form != form)
                    shaped = Shaped{ .form = form };
            })
        .property(
            "side", [](const Shaped& shaped) { return shaped.side; },
            [](Shaped& shaped, float side) {
                if (shaped.form == Form::Square)
                    shaped.side = side;
            })
        .activeWhen("shape", Form::Square)
        .property(
            "radius", [](const Shaped& shaped) { return shaped.radius; },
            [](Shaped& shaped, float radius) {
                if (shaped.form == Form::Round)
                    shaped.radius = radius;
            })
        .activeWhen("shape", Form::Round);
    REQUIRE(builder->status().has_value());
}

// A device-less world with the built-in and the game's types registered, and its undo history.
struct Fixture
{
    Fixture()
    {
        REQUIRE(aegis::world::registerComponents(types).has_value());
        auto health = aegis::world::registerComponent<Health>(types, "Health");
        REQUIRE(health.has_value());
        health->field("value", &Health::value);
        auto patrol = aegis::scripting::registerScript<Patrol>(types, "Patrol");
        REQUIRE(patrol.has_value());
        patrol->field("speed", &Patrol::speed);
        auto wander = aegis::scripting::registerScript<Wander>(types, "Wander");
        REQUIRE(wander.has_value());
        wander->field("radius", &Wander::radius);
        auto sensor = aegis::world::registerComponent<Sensor>(types, "Sensor");
        REQUIRE(sensor.has_value());
        sensor->field("target", &Sensor::target);
    }

    auto edits() -> EditWorld { return EditWorld{ types, registry() }; }
    auto registry() -> Registry& { return world.registry(); }
    auto idOf(Entity entity) -> std::uint64_t { return registry().get<StableId>(entity).value; }
    auto find(std::uint64_t id) -> Entity { return registry().find(StableId{ id }); }

    auto undo() -> bool
    {
        const auto entry = history.undo();
        return !entry.empty() && applyEdits(edits(), entry, EditSide::Old).empty();
    }

    auto redo() -> bool
    {
        const auto entry = history.redo();
        return !entry.empty() && applyEdits(edits(), entry, EditSide::New).empty();
    }

    // The StableIds of the entity's children, in sibling order.
    auto childIds(Entity parent) -> std::vector<std::uint64_t>
    {
        std::vector<std::uint64_t> ids;
        if (!registry().has<Children>(parent))
            return ids;
        for (auto child = registry().get<Children>(parent).first; child; child = registry().get<Siblings>(child).next)
            ids.push_back(idOf(child));
        return ids;
    }

    // The StableId the entity's Sensor names.
    auto targetOf(Entity entity) -> std::uint64_t { return registry().get<Sensor>(entity).target.id.value; }

    // A new entity whose Sensor names 'target'.
    auto sensor(std::string name, Entity target) -> Entity
    {
        const auto entity = registry().create(std::move(name));
        registry().add<Sensor>(entity, aegis::EntityRef{ registry().get<StableId>(target) });
        return entity;
    }

    auto parentOf(Entity entity) -> Entity { return registry().has<Parent>(entity) ? registry().get<Parent>(entity).entity : Entity{}; }

    auto scriptNames(Entity entity) -> std::vector<std::string>
    {
        std::vector<std::string> names;
        for (const auto& entry : registry().get<aegis::scripting::Scripts>(entity).entries)
            names.push_back(entry.name);
        return names;
    }

    TypeRegistry types;
    World world;
    UndoStack history;
};

auto near(const math::Float3& a, const math::Float3& b) -> bool
{
    return math::length(a - b) < 1e-4f;
}

// The entity of a scene instance whose scene is one entity with 'shaped', as the asset library would have loaded it.
auto shapedMember(Fixture& f, const Shaped& shaped) -> Entity
{
    REQUIRE(aegis::serialize::registerComponents(f.types).has_value());
    registerShaped(f.types);
    World source;
    const auto block = source.registry().create("Block");
    source.registry().add<Shaped>(block, shaped);
    const auto blockId = source.registry().get<StableId>(block).value;
    auto saved = aegis::serialize::saveScene(source.registry(), f.types, block, 0x5ce4e);
    REQUIRE(saved.has_value());
    const auto scene = aegis::assets::AssetRef<aegis::serialize::Scene>::ready(aegis::assets::AssetId{ 0x5ce4e }, std::make_shared<aegis::serialize::Scene>(std::move(*saved)));
    const auto prepare = [&scene](const aegis::reflect::TypeInfo& type, void* component) {
        if (type.type == typeid(aegis::serialize::SceneInstance))
            static_cast<aegis::serialize::SceneInstance*>(component)->scene = scene;
    };
    auto holder = aegis::serialize::instantiate(f.registry(), f.types, scene, Entity{}, prepare);
    REQUIRE(holder.has_value());
    const auto member = f.find(aegis::serialize::deriveEntityId(f.idOf(*holder), blockId));
    REQUIRE(member);
    return member;
}

// The value of the override of the member's Shaped field 'field'; none if it has none.
auto shapedOverride(Fixture& f, Entity member, std::string_view field) -> std::optional<aegis::reflect::Value>
{
    const auto& instanceMember = f.registry().get<aegis::serialize::InstanceMember>(member);
    const auto& instance = f.registry().get<aegis::serialize::SceneInstance>(f.find(instanceMember.holder));
    const auto* found = instance.findOverride(instanceMember.localId, "Shaped", field);
    return found ? std::optional{ found->value } : std::nullopt;
}
}

TEST_SUITE("editor::createEntity")
{
    TEST_CASE("undo removes the entity and redo restores it with its StableId")
    {
        Fixture f;
        const auto parent = f.registry().create("Parent");
        const auto created = createEntity(f.edits(), f.history, "Lamp", parent);
        REQUIRE(created.has_value());
        const auto id = f.idOf(*created);
        CHECK(f.childIds(parent) == std::vector{ id });

        CHECK(f.undo());
        CHECK_FALSE(f.find(id));
        CHECK(f.childIds(parent).empty());

        CHECK(f.redo());
        const auto restored = f.find(id);
        REQUIRE(restored);
        CHECK(f.registry().get<Name>(restored).name == "Lamp");
        CHECK(f.childIds(parent) == std::vector{ id });
    }

    TEST_CASE("an entity created with components has them, and one undo removes it with them")
    {
        Fixture f;
        const auto* light = f.types.find("PointLight");
        const auto* camera = f.types.find("Camera");
        REQUIRE(light);
        REQUIRE(camera);
        const std::array components{ light, camera };
        const auto before = f.registry().entityCount();

        const auto created = createEntity(f.edits(), f.history, "Lamp", {}, components);
        REQUIRE(created.has_value());
        CHECK(f.registry().has<aegis::PointLight>(*created));
        CHECK(f.registry().has<aegis::Camera>(*created));
        CHECK(f.registry().get<aegis::PointLight>(*created).intensity == aegis::PointLight{}.intensity);
        const auto id = f.idOf(*created);

        CHECK(f.undo());
        CHECK_FALSE(f.find(id));
        CHECK(f.registry().entityCount() == before);
        CHECK_FALSE(f.history.canUndo()); // Creating it was the only edit

        CHECK(f.redo());
        const auto restored = f.find(id);
        REQUIRE(restored);
        CHECK(f.registry().has<aegis::PointLight>(restored));
        CHECK(f.registry().has<aegis::Camera>(restored));
        CHECK(f.registry().get<aegis::PointLight>(restored).intensity == aegis::PointLight{}.intensity);
    }

    TEST_CASE("a component of a new child is kept by undo and redo under its parent")
    {
        Fixture f;
        const auto parent = f.registry().create("Parent");
        const std::array components{ f.types.find("DirectionalLight") };
        const auto created = createEntity(f.edits(), f.history, "Sun", parent, components);
        REQUIRE(created.has_value());
        const auto id = f.idOf(*created);

        CHECK(f.undo());
        CHECK(f.childIds(parent).empty());
        CHECK(f.redo());
        CHECK(f.childIds(parent) == std::vector{ id });
        CHECK(f.registry().has<aegis::DirectionalLight>(f.find(id)));
    }

    TEST_CASE("a script is not a component to create an entity with")
    {
        Fixture f;
        const std::array components{ f.types.find("Patrol") };
        const auto before = f.registry().entityCount();
        CHECK_FALSE(createEntity(f.edits(), f.history, "Guard", {}, components).has_value());
        CHECK(f.registry().entityCount() == before);
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::instantiateEntity")
{
    // A scene of a lamp with a bulb, as the asset library would have loaded it, and the instances of it it makes.
    struct InstanceFixture : Fixture
    {
        InstanceFixture()
        {
            REQUIRE(aegis::serialize::registerComponents(types).has_value());
            World source;
            auto& registry = source.registry();
            const auto lamp = registry.create("Lamp");
            REQUIRE(registry.addChild(lamp, registry.create("Bulb")).has_value());
            auto saved = aegis::serialize::saveScene(registry, types, lamp, sceneId);
            REQUIRE(saved.has_value());
            scene = aegis::assets::AssetRef<aegis::serialize::Scene>::ready(aegis::assets::AssetId{ sceneId }, std::make_shared<aegis::serialize::Scene>(std::move(*saved)));
        }

        // Resolves the scene of a SceneInstance read back from a snapshot, as the asset library does.
        auto instanceEdits() -> EditWorld
        {
            return EditWorld{ types, registry(), [this](const aegis::reflect::TypeInfo& type, void* component) {
                                 if (type.type == typeid(aegis::serialize::SceneInstance))
                                     static_cast<aegis::serialize::SceneInstance*>(component)->scene = scene;
                             } };
        }

        auto create(Entity parent) -> std::expected<Entity, aegis::editor::Error>
        {
            auto holder = aegis::serialize::instantiate(registry(), types, scene, parent);
            if (!holder)
                return aegis::editor::makeError(holder.error(), "cannot instantiate the scene");
            return *holder;
        }

        static constexpr std::uint64_t sceneId{ 0x5ce4e };
        aegis::assets::AssetRef<aegis::serialize::Scene> scene;
    };

    TEST_CASE("undo removes the instance and redo restores the holder and the scene's entities")
    {
        InstanceFixture f;
        auto& registry = f.registry();
        const auto parent = registry.create("Parent");
        const auto before = registry.entityCount();
        const auto holder = instantiateEntity(f.instanceEdits(), f.history, parent, [&f](Entity at) { return f.create(at); });
        REQUIRE(holder.has_value());
        const auto holderId = f.idOf(*holder);
        const auto memberIds = f.childIds(*holder);
        CHECK(memberIds.size() == 1); // The lamp
        CHECK(f.childIds(parent) == std::vector{ holderId });
        CHECK(registry.entityCount() == before + 3);

        const auto undone = f.history.undo();
        REQUIRE_FALSE(undone.empty());
        CHECK(applyEdit(f.instanceEdits(), undone.front(), EditSide::Old).has_value());
        CHECK_FALSE(f.find(holderId));
        CHECK(registry.entityCount() == before);

        const auto redone = f.history.redo();
        REQUIRE_FALSE(redone.empty());
        CHECK(applyEdit(f.instanceEdits(), redone.front(), EditSide::New).has_value());
        const auto restored = f.find(holderId);
        REQUIRE(restored);
        CHECK(f.childIds(parent) == std::vector{ holderId });
        CHECK(f.childIds(restored) == memberIds); // Derived from the holder's ID, so the same
        CHECK(registry.entityCount() == before + 3);
    }

    TEST_CASE("refuses a parent of a scene instance without creating anything")
    {
        InstanceFixture f;
        const auto member = f.registry().create("Member");
        f.registry().add<aegis::serialize::InstanceMember>(member);
        bool created = false;
        const auto holder = instantiateEntity(f.instanceEdits(), f.history, member, [&](Entity at) {
            created = true;
            return f.create(at);
        });
        CHECK_FALSE(holder.has_value());
        CHECK_FALSE(created);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("passes on the error of a failed instance and records nothing")
    {
        InstanceFixture f;
        const auto holder = instantiateEntity(f.instanceEdits(), f.history, {}, [](Entity) -> std::expected<Entity, aegis::editor::Error> { return aegis::editor::makeAssetError("no such scene", "cannot instantiate"); });
        REQUIRE_FALSE(holder.has_value());
        CHECK(holder.error().code == aegis::editor::ErrorCode::AssetFailed);
        CHECK(holder.error().assets == "no such scene");
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::destroyEntity")
{
    TEST_CASE("destroys the subtree and undo restores the same StableIds, hierarchy and values")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto holder = registry.create("Holder");
        const auto before = registry.create("Before");
        const auto lamp = registry.create("Lamp", math::Float3{ 1.0f, 2.0f, 3.0f });
        const auto after = registry.create("After");
        for (const auto child : { before, lamp, after })
            REQUIRE(registry.addChild(holder, child).has_value());
        const auto bulb = registry.create("Bulb");
        const auto glass = registry.create("Glass");
        REQUIRE(registry.addChild(lamp, bulb).has_value());
        REQUIRE(registry.addChild(lamp, glass).has_value());
        registry.add<Health>(bulb).value = 7.0f;
        REQUIRE(aegis::scripting::attachScript(registry, f.types, lamp, "Patrol").has_value());

        const auto lampId = f.idOf(lamp);
        const auto bulbId = f.idOf(bulb);
        const auto glassId = f.idOf(glass);
        const auto siblings = f.childIds(holder);

        REQUIRE(destroyEntity(f.edits(), f.history, lamp).has_value());
        CHECK_FALSE(f.find(lampId));
        CHECK_FALSE(f.find(bulbId));
        CHECK_FALSE(f.find(glassId));
        CHECK(registry.entityCount() == 3);

        CHECK(f.undo());
        const auto restored = f.find(lampId);
        REQUIRE(restored);
        CHECK(f.childIds(holder) == siblings); // Back between its siblings
        CHECK(f.childIds(restored) == std::vector{ bulbId, glassId });
        CHECK(near(registry.get<Transform>(restored).location, math::Float3{ 1.0f, 2.0f, 3.0f }));
        CHECK(registry.get<Health>(f.find(bulbId)).value == 7.0f);
        CHECK(f.scriptNames(restored) == std::vector<std::string>{ "Patrol" });

        CHECK(f.redo());
        CHECK_FALSE(f.find(lampId));
        CHECK_FALSE(f.find(bulbId));
        CHECK(registry.entityCount() == 3);
    }

    TEST_CASE("refuses an entity of a scene instance")
    {
        Fixture f;
        const auto member = f.registry().create("Member");
        f.registry().add<aegis::serialize::InstanceMember>(member);
        const auto destroyed = destroyEntity(f.edits(), f.history, member);
        REQUIRE_FALSE(destroyed.has_value());
        CHECK(destroyed.error().code == aegis::editor::ErrorCode::NotEditable);
        CHECK(f.registry().valid(member));
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::destroyEntities")
{
    TEST_CASE("two roots are one undo entry that undo restores together")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto lamp = registry.create("Lamp");
        REQUIRE(registry.addChild(lamp, registry.create("Bulb")).has_value());
        const auto helmet = registry.create("Helmet");
        const auto kept = registry.create("Kept");
        const auto lampId = f.idOf(lamp);
        const auto helmetId = f.idOf(helmet);
        const std::array roots{ lamp, helmet };

        REQUIRE(destroyEntities(f.edits(), f.history, roots).has_value());
        CHECK_FALSE(f.find(lampId));
        CHECK_FALSE(f.find(helmetId));
        CHECK(registry.valid(kept));
        CHECK(registry.entityCount() == 1);
        CHECK(aegis::editor::entryTitle(f.history.nextUndo(), f.history.nextUndoTitle(), registry) == "Delete 2 entities");

        CHECK(f.undo());
        CHECK(f.find(lampId));
        CHECK(f.find(helmetId));
        CHECK(registry.entityCount() == 4);
        CHECK_FALSE(f.history.canUndo());
        CHECK(f.redo());
        CHECK(registry.entityCount() == 1);
    }

    TEST_CASE("one root records the entry of its own destroy")
    {
        Fixture f;
        const auto lamp = f.registry().create("Lamp");
        const std::array roots{ lamp };
        REQUIRE(destroyEntities(f.edits(), f.history, roots).has_value());
        CHECK(aegis::editor::entryTitle(f.history.nextUndo(), f.history.nextUndoTitle(), f.registry()) == "Delete 'Lamp'");
    }

    TEST_CASE("skips a root that fails, destroys the others and returns the first failure")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto member = registry.create("Member");
        registry.add<aegis::serialize::InstanceMember>(member);
        const auto lamp = registry.create("Lamp");
        const auto lampId = f.idOf(lamp);
        const std::array roots{ member, lamp };

        const auto destroyed = destroyEntities(f.edits(), f.history, roots);
        REQUIRE_FALSE(destroyed.has_value());
        CHECK(destroyed.error().code == aegis::editor::ErrorCode::NotEditable);
        CHECK(registry.valid(member));
        CHECK_FALSE(f.find(lampId));
        CHECK(f.undo());
        CHECK(f.find(lampId));
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::unpackInstances")
{
    TEST_CASE("two holders are one undo entry that undo links again")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto first = registry.create("First");
        const auto second = registry.create("Second");
        registry.add<aegis::serialize::SceneInstance>(first);
        registry.add<aegis::serialize::SceneInstance>(second);
        const std::array holders{ first, second };

        REQUIRE(unpackInstances(f.edits(), f.history, holders).has_value());
        CHECK_FALSE(registry.has<aegis::serialize::SceneInstance>(first));
        CHECK_FALSE(registry.has<aegis::serialize::SceneInstance>(second));
        CHECK(aegis::editor::entryTitle(f.history.nextUndo(), f.history.nextUndoTitle(), registry) == "Unpack 2 instances");

        CHECK(f.undo());
        CHECK(registry.has<aegis::serialize::SceneInstance>(first));
        CHECK(registry.has<aegis::serialize::SceneInstance>(second));
        CHECK_FALSE(f.history.canUndo());
        CHECK(f.redo());
        CHECK_FALSE(registry.has<aegis::serialize::SceneInstance>(first));
        CHECK_FALSE(registry.has<aegis::serialize::SceneInstance>(second));
    }

    TEST_CASE("skips an entity that holds no instance, unpacks the others and returns the first failure")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto plain = registry.create("Plain");
        const auto holder = registry.create("Holder");
        registry.add<aegis::serialize::SceneInstance>(holder);
        const std::array holders{ plain, holder };

        const auto unpacked = unpackInstances(f.edits(), f.history, holders);
        REQUIRE_FALSE(unpacked.has_value());
        CHECK(unpacked.error().code == aegis::editor::ErrorCode::MissingComponent);
        CHECK_FALSE(registry.has<aegis::serialize::SceneInstance>(holder));
        CHECK(f.undo());
        CHECK(registry.has<aegis::serialize::SceneInstance>(holder));
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::duplicateEntities")
{
    TEST_CASE("a copy, and an entity whose delete is undone, are placed in a world that has begun")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto lamp = registry.create("Lamp", math::Float3{ 5.0f, 0.0f, 2.0f });
        const auto bulb = registry.create("Bulb", math::Float3{ 1.0f, 0.0f, 0.0f });
        REQUIRE(registry.addChild(lamp, bulb).has_value());
        const auto lampId = f.idOf(lamp);
        const auto bulbId = f.idOf(bulb);
        aegis::world::TransformSystem transforms;
        transforms.onBegin(registry);
        const auto location = [&registry](Entity entity) { return registry.get<aegis::GlobalTransform>(entity).location(); };

        const std::array roots{ lamp };
        const auto copies = duplicateEntities(f.edits(), f.history, roots);
        REQUIRE(copies.has_value());
        transforms.onUpdate(registry, 0.0f);
        CHECK(location(copies->front()) == math::Float3{ 5.0f, 0.0f, 2.0f });
        CHECK(location(registry.get<Children>(copies->front()).first) == math::Float3{ 6.0f, 0.0f, 2.0f });

        REQUIRE(destroyEntity(f.edits(), f.history, lamp).has_value());
        REQUIRE(f.undo());
        transforms.onUpdate(registry, 0.0f);
        CHECK(location(f.find(lampId)) == math::Float3{ 5.0f, 0.0f, 2.0f });
        CHECK(location(f.find(bulbId)) == math::Float3{ 6.0f, 0.0f, 2.0f });
    }

    TEST_CASE("copies the subtree with new StableIds right after the original")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto holder = registry.create("Holder");
        const auto lamp = registry.create("Lamp");
        const auto last = registry.create("Last");
        REQUIRE(registry.addChild(holder, lamp).has_value());
        REQUIRE(registry.addChild(holder, last).has_value());
        const auto bulb = registry.create("Bulb");
        REQUIRE(registry.addChild(lamp, bulb).has_value());
        registry.add<Health>(bulb).value = 3.0f;

        const std::array roots{ lamp };
        const auto copies = duplicateEntities(f.edits(), f.history, roots);
        REQUIRE(copies.has_value());
        REQUIRE(copies->size() == 1);
        const auto copy = copies->front();
        const auto copyId = f.idOf(copy);
        CHECK(copyId != f.idOf(lamp));
        CHECK(f.childIds(holder) == std::vector{ f.idOf(lamp), copyId, f.idOf(last) });
        const auto copyChildren = f.childIds(copy);
        REQUIRE(copyChildren.size() == 1);
        CHECK(copyChildren[0] != f.idOf(bulb));
        CHECK(registry.get<Health>(f.find(copyChildren[0])).value == 3.0f);
        CHECK(f.history.nextUndoTitle() == "Duplicate 'Lamp'");

        CHECK(f.undo());
        CHECK_FALSE(f.find(copyId));
        CHECK_FALSE(f.find(copyChildren[0]));
        CHECK(f.childIds(holder) == std::vector{ f.idOf(lamp), f.idOf(last) });

        CHECK(f.redo());
        CHECK(f.find(copyId));
        CHECK(f.find(copyChildren[0]));
        CHECK(f.childIds(holder) == std::vector{ f.idOf(lamp), copyId, f.idOf(last) });
    }

    TEST_CASE("a pair under one root names the copies")
    {
        Fixture f;
        const auto pair = f.registry().create("Pair");
        const auto gate = f.registry().create("Gate");
        const auto sensor = f.sensor("Sensor", gate);
        REQUIRE(f.registry().addChild(pair, sensor).has_value());
        REQUIRE(f.registry().addChild(pair, gate).has_value());

        const std::array roots{ pair };
        const auto copies = duplicateEntities(f.edits(), f.history, roots);
        REQUIRE(copies.has_value());
        const auto children = f.childIds(copies->front());
        REQUIRE(children.size() == 2);
        CHECK(children[1] != f.idOf(gate));
        CHECK(f.targetOf(f.find(children[0])) == children[1]);
        CHECK(f.targetOf(sensor) == f.idOf(gate));
    }

    TEST_CASE("two selected roots that name each other are one undo entry whose copies name each other")
    {
        Fixture f;
        const auto gate = f.registry().create("Gate");
        const auto sensor = f.sensor("Sensor", gate);
        f.registry().add<Sensor>(gate, aegis::EntityRef{ f.registry().get<StableId>(sensor) });

        const std::array roots{ sensor, gate };
        const auto copies = duplicateEntities(f.edits(), f.history, roots);
        REQUIRE(copies.has_value());
        REQUIRE(copies->size() == 2);
        const auto sensorCopy = f.idOf((*copies)[0]);
        const auto gateCopy = f.idOf((*copies)[1]);
        CHECK(sensorCopy != f.idOf(sensor));
        CHECK(gateCopy != f.idOf(gate));
        CHECK(f.targetOf((*copies)[0]) == gateCopy);
        CHECK(f.targetOf((*copies)[1]) == sensorCopy);
        CHECK(f.history.nextUndoTitle() == "Duplicate 2 entities");

        CHECK(f.undo());
        CHECK_FALSE(f.find(sensorCopy));
        CHECK_FALSE(f.find(gateCopy));
        CHECK_FALSE(f.history.canUndo());

        CHECK(f.redo());
        REQUIRE(f.find(sensorCopy));
        REQUIRE(f.find(gateCopy));
        CHECK(f.targetOf(f.find(sensorCopy)) == gateCopy);
        CHECK(f.targetOf(f.find(gateCopy)) == sensorCopy);
    }

    TEST_CASE("a copy of the referencing entity alone names the original")
    {
        Fixture f;
        const auto gate = f.registry().create("Gate");
        const auto sensor = f.sensor("Sensor", gate);

        const std::array roots{ sensor };
        const auto copies = duplicateEntities(f.edits(), f.history, roots);
        REQUIRE(copies.has_value());
        CHECK(f.targetOf(copies->front()) == f.idOf(gate));
    }

    TEST_CASE("a duplicated holder whose override names one of its members names its own member")
    {
        Fixture f;
        REQUIRE(aegis::serialize::registerComponents(f.types).has_value());
        // A scene of a lamp with a bulb, both with a Sensor, as the asset library would have loaded it
        World source;
        const auto lamp = source.registry().create("Lamp");
        const auto bulb = source.registry().create("Bulb");
        REQUIRE(source.registry().addChild(lamp, bulb).has_value());
        source.registry().add<Sensor>(lamp);
        source.registry().add<Sensor>(bulb);
        const auto lampId = source.registry().get<StableId>(lamp).value;
        const auto bulbId = source.registry().get<StableId>(bulb).value;
        auto saved = aegis::serialize::saveScene(source.registry(), f.types, lamp, 0x5ce4e);
        REQUIRE(saved.has_value());
        const auto scene = aegis::assets::AssetRef<aegis::serialize::Scene>::ready(aegis::assets::AssetId{ 0x5ce4e }, std::make_shared<aegis::serialize::Scene>(std::move(*saved)));
        const auto prepare = [&scene](const aegis::reflect::TypeInfo& type, void* component) {
            if (type.type == typeid(aegis::serialize::SceneInstance))
                static_cast<aegis::serialize::SceneInstance*>(component)->scene = scene;
        };

        auto holder = aegis::serialize::instantiate(f.registry(), f.types, scene, Entity{}, prepare);
        REQUIRE(holder.has_value());
        const auto holderId = f.idOf(*holder);
        f.registry().get<aegis::serialize::SceneInstance>(*holder).setOverride({ .entity = lampId, .component = "Sensor", .field = "target", .value = aegis::serialize::deriveEntityId(holderId, bulbId) });

        const std::array roots{ *holder };
        const auto copies = duplicateEntities(EditWorld{ f.types, f.registry(), prepare }, f.history, roots);
        REQUIRE(copies.has_value());
        const auto copyId = f.idOf(copies->front());
        CHECK(copyId != holderId);
        CHECK(f.targetOf(f.find(aegis::serialize::deriveEntityId(copyId, lampId))) == aegis::serialize::deriveEntityId(copyId, bulbId));
    }

    TEST_CASE("an entity of a scene instance among the roots copies nothing")
    {
        Fixture f;
        const auto lamp = f.registry().create("Lamp");
        const auto member = f.registry().create("Member");
        f.registry().add<aegis::serialize::InstanceMember>(member);
        const auto count = std::ranges::distance(f.registry().view<StableId>());

        const std::array roots{ lamp, member };
        const auto copies = duplicateEntities(f.edits(), f.history, roots);
        REQUIRE_FALSE(copies.has_value());
        CHECK(copies.error().code == aegis::editor::ErrorCode::NotEditable);
        CHECK(std::ranges::distance(f.registry().view<StableId>()) == count);
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::revertOverrides")
{
    TEST_CASE("an entity reference names the entity a fresh instance names")
    {
        Fixture f;
        REQUIRE(aegis::serialize::registerComponents(f.types).has_value());
        // A scene of a lamp whose Sensor names its bulb, as the asset library would have loaded it
        World source;
        const auto lamp = source.registry().create("Lamp");
        const auto bulb = source.registry().create("Bulb");
        REQUIRE(source.registry().addChild(lamp, bulb).has_value());
        source.registry().add<Sensor>(lamp, aegis::EntityRef{ source.registry().get<StableId>(bulb) });
        const auto lampId = source.registry().get<StableId>(lamp).value;
        const auto bulbId = source.registry().get<StableId>(bulb).value;
        auto saved = aegis::serialize::saveScene(source.registry(), f.types, lamp, 0x5ce4e);
        REQUIRE(saved.has_value());
        const auto scene = aegis::assets::AssetRef<aegis::serialize::Scene>::ready(aegis::assets::AssetId{ 0x5ce4e }, std::make_shared<aegis::serialize::Scene>(std::move(*saved)));
        const auto prepare = [&scene](const aegis::reflect::TypeInfo& type, void* component) {
            if (type.type == typeid(aegis::serialize::SceneInstance))
                static_cast<aegis::serialize::SceneInstance*>(component)->scene = scene;
        };
        const EditWorld world{ f.types, f.registry(), prepare };

        auto holder = aegis::serialize::instantiate(f.registry(), f.types, scene, Entity{}, prepare);
        REQUIRE(holder.has_value());
        const auto holderId = f.idOf(*holder);
        const auto member = f.find(aegis::serialize::deriveEntityId(holderId, lampId));
        REQUIRE(member);
        const auto fresh = aegis::serialize::deriveEntityId(holderId, bulbId);
        REQUIRE(f.targetOf(member) == fresh);

        const auto* type = f.types.find<Sensor>();
        REQUIRE(type);
        REQUIRE(aegis::editor::editField(world, f.history, member, *type, std::nullopt, "target", aegis::reflect::Value{ holderId }).has_value());
        REQUIRE(f.targetOf(member) == holderId);

        REQUIRE(aegis::editor::revertOverrides(world, f.history, member, *type).has_value());
        CHECK(f.targetOf(member) == fresh);
        CHECK(f.registry().get<aegis::serialize::SceneInstance>(*holder).overrides.empty());

        CHECK(f.undo());
        CHECK(f.targetOf(member) == holderId);
        CHECK(f.redo());
        CHECK(f.targetOf(member) == fresh);
    }
}

TEST_SUITE("editor::pasteSubtrees")
{
    TEST_CASE("Cut then Paste in the same world keeps the IDs and the references")
    {
        Fixture f;
        const auto gate = f.registry().create("Gate");
        const auto sensor = f.sensor("Sensor", gate);
        const auto gateId = f.idOf(gate);
        const auto sensorId = f.idOf(sensor);

        const std::array roots{ sensor, gate };
        auto copied = aegis::editor::copySubtrees(f.edits(), roots);
        REQUIRE(copied.has_value());
        REQUIRE(destroyEntity(f.edits(), f.history, sensor).has_value());
        REQUIRE(destroyEntity(f.edits(), f.history, gate).has_value());

        auto pasted = aegis::editor::pasteSubtrees(f.edits(), f.history, Entity{}, 0, *copied);
        REQUIRE(pasted.has_value());
        REQUIRE(pasted->size() == 2);
        CHECK(f.idOf((*pasted)[0]) == sensorId);
        CHECK(f.idOf((*pasted)[1]) == gateId);
        CHECK(f.targetOf((*pasted)[0]) == gateId);
    }

    TEST_CASE("Copy, Delete and Paste keeps the ID of the deleted entity only")
    {
        Fixture f;
        const auto gate = f.registry().create("Gate");
        const auto sensor = f.sensor("Sensor", gate);
        const auto gateId = f.idOf(gate);
        const auto sensorId = f.idOf(sensor);

        const std::array roots{ sensor, gate };
        auto copied = aegis::editor::copySubtrees(f.edits(), roots);
        REQUIRE(copied.has_value());
        REQUIRE(destroyEntity(f.edits(), f.history, gate).has_value());

        auto pasted = aegis::editor::pasteSubtrees(f.edits(), f.history, Entity{}, 0, *copied);
        REQUIRE(pasted.has_value());
        REQUIRE(pasted->size() == 2);
        CHECK(f.idOf((*pasted)[0]) != sensorId);
        CHECK(f.idOf((*pasted)[1]) == gateId);
        // The original and the copy both name the pasted gate
        CHECK(f.targetOf((*pasted)[0]) == gateId);
        CHECK(f.targetOf(sensor) == gateId);
    }

    TEST_CASE("a paste into an empty world keeps the IDs and the references")
    {
        Fixture f;
        const auto gate = f.registry().create("Gate");
        const auto sensor = f.sensor("Sensor", gate);
        const std::array roots{ sensor, gate };
        auto copied = aegis::editor::copySubtrees(f.edits(), roots);
        REQUIRE(copied.has_value());

        // Through the clipboard's text, into another world
        Fixture other;
        auto read = aegis::serialize::parseSubtrees(aegis::serialize::writeSubtrees(*copied), other.types);
        REQUIRE(read.has_value());
        auto pasted = aegis::editor::pasteSubtrees(other.edits(), other.history, Entity{}, 0, *read);
        REQUIRE(pasted.has_value());
        REQUIRE(pasted->size() == 2);
        CHECK(other.idOf((*pasted)[0]) == f.idOf(sensor));
        CHECK(other.idOf((*pasted)[1]) == f.idOf(gate));
        CHECK(other.targetOf((*pasted)[0]) == f.idOf(gate));
    }

    TEST_CASE("a pasted pair in the world it was copied from names the copies")
    {
        Fixture f;
        const auto gate = f.registry().create("Gate");
        const auto sensor = f.sensor("Sensor", gate);
        const std::array roots{ sensor, gate };
        auto copied = aegis::editor::copySubtrees(f.edits(), roots);
        REQUIRE(copied.has_value());

        auto pasted = aegis::editor::pasteSubtrees(f.edits(), f.history, Entity{}, 0, *copied);
        REQUIRE(pasted.has_value());
        REQUIRE(pasted->size() == 2);
        CHECK(f.idOf((*pasted)[1]) != f.idOf(gate));
        CHECK(f.targetOf((*pasted)[0]) == f.idOf((*pasted)[1]));
    }

    TEST_CASE("pastes copies with new StableIds under the parent as one undo entry that undo removes")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto lamp = registry.create("Lamp");
        const auto bulb = registry.create("Bulb");
        REQUIRE(registry.addChild(lamp, bulb).has_value());
        registry.add<Health>(bulb).value = 3.0f;
        const auto crate = registry.create("Crate");
        const auto holder = registry.create("Holder");
        const auto first = registry.create("First");
        const auto last = registry.create("Last");
        REQUIRE(registry.addChild(holder, first).has_value());
        REQUIRE(registry.addChild(holder, last).has_value());

        const std::array roots{ lamp, crate };
        auto copied = aegis::editor::copySubtrees(f.edits(), roots);
        REQUIRE(copied.has_value());
        auto pasted = aegis::editor::pasteSubtrees(f.edits(), f.history, holder, 1, *copied);
        REQUIRE(pasted.has_value());
        REQUIRE(pasted->size() == 2);
        const auto lampCopy = f.idOf((*pasted)[0]);
        const auto crateCopy = f.idOf((*pasted)[1]);
        CHECK(lampCopy != f.idOf(lamp));
        CHECK(crateCopy != f.idOf(crate));
        CHECK(f.childIds(holder) == std::vector{ f.idOf(first), lampCopy, crateCopy, f.idOf(last) });
        const auto bulbCopy = f.childIds((*pasted)[0]);
        REQUIRE(bulbCopy.size() == 1);
        CHECK(bulbCopy[0] != f.idOf(bulb));
        CHECK(registry.get<Health>(f.find(bulbCopy[0])).value == 3.0f);
        CHECK(f.history.nextUndoTitle() == "Paste 2 entities");

        CHECK(f.undo());
        CHECK_FALSE(f.find(lampCopy));
        CHECK_FALSE(f.find(crateCopy));
        CHECK_FALSE(f.find(bulbCopy[0]));
        CHECK(f.childIds(holder) == std::vector{ f.idOf(first), f.idOf(last) });
        CHECK_FALSE(f.history.canUndo());

        CHECK(f.redo());
        CHECK(f.childIds(holder) == std::vector{ f.idOf(first), lampCopy, crateCopy, f.idOf(last) });
        CHECK(f.find(bulbCopy[0]));
    }

    TEST_CASE("a root copied from under a moved parent keeps its world transform under another")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto oldParent = registry.create("Old", math::Float3{ 10.0f, 0.0f, 0.0f });
        const auto lamp = registry.create("Lamp", math::Float3{ 1.0f, 0.0f, 0.0f });
        const auto bulb = registry.create("Bulb", math::Float3{ 0.0f, 0.0f, 1.0f });
        REQUIRE(registry.addChild(oldParent, lamp).has_value());
        REQUIRE(registry.addChild(lamp, bulb).has_value());
        registry.get<Transform>(oldParent).location = math::Float3{ 20.0f, 0.0f, 0.0f };
        const auto lampWorld = aegis::world::globalFromTransforms(registry, lamp).location();
        const auto bulbWorld = aegis::world::globalFromTransforms(registry, bulb).location();
        const auto newParent = registry.create("New", math::Float3{ 0.0f, 5.0f, 0.0f }, math::Quat::identity(), math::Float3{ 2.0f });

        // Through the clipboard's text, as Copy and Paste take it
        const std::array roots{ lamp };
        auto copied = aegis::editor::copySubtrees(f.edits(), roots);
        REQUIRE(copied.has_value());
        auto read = aegis::serialize::parseSubtrees(aegis::serialize::writeSubtrees(*copied), f.types);
        REQUIRE(read.has_value());
        auto pasted = aegis::editor::pasteSubtrees(f.edits(), f.history, newParent, 0, *read);
        REQUIRE(pasted.has_value());
        REQUIRE(pasted->size() == 1);

        const auto copy = pasted->front();
        CHECK(f.parentOf(copy) == newParent);
        CHECK(near(aegis::world::globalFromTransforms(registry, copy).location(), lampWorld));
        CHECK(near(registry.get<Transform>(copy).location, math::Float3{ 10.5f, -2.5f, 0.0f }));
        CHECK(f.history.nextUndoTitle() == "Paste 'Lamp'");
        const auto copyChildren = f.childIds(copy);
        REQUIRE(copyChildren.size() == 1);
        // Its child keeps its local Transform, so the whole subtree keeps its world pose
        CHECK(near(registry.get<Transform>(f.find(copyChildren[0])).location, math::Float3{ 0.0f, 0.0f, 1.0f }));
        CHECK(near(aegis::world::globalFromTransforms(registry, f.find(copyChildren[0])).location(), bulbWorld));

        // Redo restores the copy where the paste put it
        const auto copyId = f.idOf(copy);
        CHECK(f.undo());
        CHECK_FALSE(f.find(copyId));
        CHECK(f.redo());
        REQUIRE(f.find(copyId));
        CHECK(near(aegis::world::globalFromTransforms(registry, f.find(copyId)).location(), lampWorld));
    }
}

TEST_SUITE("editor::addComponent")
{
    TEST_CASE("undo removes the added component and redo adds it again")
    {
        Fixture f;
        const auto entity = f.registry().create();
        const auto* health = f.types.find("Health");
        REQUIRE(health);

        REQUIRE(addComponent(f.edits(), f.history, entity, *health).has_value());
        CHECK(f.registry().has<Health>(entity));
        CHECK(f.undo());
        CHECK_FALSE(f.registry().has<Health>(entity));
        CHECK(f.redo());
        CHECK(f.registry().has<Health>(entity));
    }
}

TEST_SUITE("editor::removeComponent")
{
    TEST_CASE("undo adds the component back with its field values")
    {
        Fixture f;
        const auto entity = f.registry().create();
        f.registry().add<Health>(entity).value = 42.0f;
        const auto* health = f.types.find("Health");
        REQUIRE(health);

        REQUIRE(removeComponent(f.edits(), f.history, entity, *health).has_value());
        CHECK_FALSE(f.registry().has<Health>(entity));
        CHECK(f.undo());
        REQUIRE(f.registry().has<Health>(entity));
        CHECK(f.registry().get<Health>(entity).value == 42.0f);
        CHECK(f.redo());
        CHECK_FALSE(f.registry().has<Health>(entity));
    }

    TEST_CASE("refuses a required component")
    {
        Fixture f;
        const auto entity = f.registry().create();
        const auto* transform = f.types.find("Transform");
        REQUIRE(transform);
        CHECK_FALSE(removeComponent(f.edits(), f.history, entity, *transform).has_value());
        CHECK(f.registry().has<Transform>(entity));
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::attachScript")
{
    TEST_CASE("undo detaches the script and redo attaches it again")
    {
        Fixture f;
        const auto entity = f.registry().create();
        const auto* patrol = f.types.find("Patrol");
        REQUIRE(patrol);

        REQUIRE(attachScript(f.edits(), f.history, entity, *patrol).has_value());
        CHECK(f.scriptNames(entity) == std::vector<std::string>{ "Patrol" });
        CHECK(f.undo());
        CHECK(f.scriptNames(entity).empty());
        CHECK(f.redo());
        CHECK(f.scriptNames(entity) == std::vector<std::string>{ "Patrol" });
    }

    TEST_CASE("adds the components the script needs, and one undo takes both away")
    {
        Fixture f;
        REQUIRE(aegis::scripting::registerScript<Medic>(f.types, "Medic"));
        auto& registry = f.registry();
        const auto entity = registry.create("Tent");

        REQUIRE(attachScript(f.edits(), f.history, entity, *f.types.find("Medic")).has_value());
        CHECK(registry.has<Health, aegis::PointLight>(entity));
        CHECK(registry.get<Health>(entity).value == 100.0f);
        CHECK(f.scriptNames(entity) == std::vector<std::string>{ "Medic" });
        CHECK(f.history.nextUndo().size() == 3);
        CHECK(f.history.nextUndoTitle() == "Attach Medic 'Tent'");

        CHECK(f.undo());
        CHECK_FALSE(registry.has<Health>(entity));
        CHECK_FALSE(registry.has<aegis::PointLight>(entity));
        CHECK(f.scriptNames(entity).empty());
        CHECK_FALSE(f.history.canUndo());

        CHECK(f.redo());
        CHECK(registry.has<Health, aegis::PointLight>(entity));
        CHECK(f.scriptNames(entity) == std::vector<std::string>{ "Medic" });
    }

    TEST_CASE("leaves a needed component the entity has")
    {
        Fixture f;
        REQUIRE(aegis::scripting::registerScript<Medic>(f.types, "Medic"));
        auto& registry = f.registry();
        const auto entity = registry.create();
        registry.add<Health>(entity).value = 7.0f;

        REQUIRE(attachScript(f.edits(), f.history, entity, *f.types.find("Medic")).has_value());
        CHECK(registry.get<Health>(entity).value == 7.0f);
        CHECK(f.undo());
        REQUIRE(registry.has<Health>(entity));
        CHECK(registry.get<Health>(entity).value == 7.0f);
        CHECK_FALSE(registry.has<aegis::PointLight>(entity));
    }

    TEST_CASE("a refused attach adds nothing")
    {
        Fixture f;
        REQUIRE(aegis::scripting::registerScript<InstanceWatcher>(f.types, "InstanceWatcher"));
        auto& registry = f.registry();
        const auto entity = registry.create();
        const auto attach = [&] { return attachScript(f.edits(), f.history, entity, *f.types.find("InstanceWatcher")); };

        // The Health could be added; what comes after it refuses, first as it isn't registered
        const auto unknown = attach();
        REQUIRE_FALSE(unknown.has_value());
        CHECK_FALSE(registry.has<Health>(entity));

        REQUIRE(aegis::serialize::registerComponents(f.types));
        const auto link = attach();
        REQUIRE_FALSE(link.has_value());
        CHECK(link.error().code == aegis::editor::ErrorCode::InstanceLink);
        CHECK_FALSE(registry.has<Health>(entity));
        CHECK_FALSE(registry.has<aegis::scripting::Scripts>(entity));
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("refuses a script that needs a singleton another entity has")
    {
        Fixture f;
        REQUIRE(aegis::scripting::registerScript<Stargazer>(f.types, "Stargazer"));
        auto& registry = f.registry();
        const auto* stargazer = f.types.find("Stargazer");
        const auto first = registry.create();
        const auto second = registry.create();

        REQUIRE(attachScript(f.edits(), f.history, first, *stargazer).has_value()); // The world has no Sky yet
        CHECK(registry.has<Health, aegis::Sky>(first));
        REQUIRE(attachScript(f.edits(), f.history, first, *stargazer).has_value()); // Its own Sky

        const auto refused = attachScript(f.edits(), f.history, second, *stargazer);
        REQUIRE_FALSE(refused.has_value());
        CHECK(refused.error().code == aegis::editor::ErrorCode::DuplicateComponent);
        CHECK_FALSE(registry.has<Health>(second));
        CHECK_FALSE(registry.has<aegis::scripting::Scripts>(second));
    }
}

TEST_SUITE("editor::detachScript")
{
    TEST_CASE("undo attaches the script back at its index with its field values")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create();
        REQUIRE(aegis::scripting::attachScript(registry, f.types, entity, "Wander").has_value());
        auto patrol = aegis::scripting::attachScript(registry, f.types, entity, "Patrol");
        REQUIRE(patrol.has_value());
        static_cast<Patrol*>(*patrol)->speed = 9.0f;
        REQUIRE(aegis::scripting::attachScript(registry, f.types, entity, "Wander").has_value());

        REQUIRE(detachScript(f.edits(), f.history, entity, 1).has_value());
        CHECK(f.scriptNames(entity) == std::vector<std::string>{ "Wander", "Wander" });
        CHECK(f.undo());
        CHECK(f.scriptNames(entity) == std::vector<std::string>{ "Wander", "Patrol", "Wander" });
        const auto& entries = registry.get<aegis::scripting::Scripts>(entity).entries;
        CHECK(static_cast<Patrol*>(entries[1].script.get())->speed == 9.0f);
    }
}

TEST_SUITE("editor::renameEntity")
{
    TEST_CASE("a name typed in one go is one entry")
    {
        Fixture f;
        const auto entity = f.registry().create("Lamp");
        REQUIRE(renameEntity(f.edits(), f.history, entity, "L", true).has_value());
        REQUIRE(renameEntity(f.edits(), f.history, entity, "Li", true).has_value());
        REQUIRE(renameEntity(f.edits(), f.history, entity, "Light", false).has_value());
        CHECK(f.registry().get<Name>(entity).name == "Light");

        CHECK(f.undo());
        CHECK(f.registry().get<Name>(entity).name == "Lamp");
        CHECK_FALSE(f.history.canUndo());
        CHECK(f.redo());
        CHECK(f.registry().get<Name>(entity).name == "Light");
    }

    TEST_CASE("a rename, its undo and its redo move the hierarchy version")
    {
        Fixture f;
        const auto entity = f.registry().create("Lamp");
        auto before = f.registry().hierarchyVersion();
        REQUIRE(renameEntity(f.edits(), f.history, entity, "Light").has_value());
        CHECK(f.registry().hierarchyVersion() != before);

        before = f.registry().hierarchyVersion();
        CHECK(f.undo());
        CHECK(f.registry().hierarchyVersion() != before);

        before = f.registry().hierarchyVersion();
        CHECK(f.redo());
        CHECK(f.registry().hierarchyVersion() != before);
    }
}

TEST_SUITE("editor::moveEntity")
{
    TEST_CASE("reparenting keeps the world position and undo restores the parent, index and Transform")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto oldParent = registry.create("Old", math::Float3{ 10.0f, 0.0f, 0.0f });
        const auto first = registry.create("First");
        const auto entity = registry.create("Moved", math::Float3{ 1.0f, 0.0f, 0.0f });
        const auto last = registry.create("Last");
        for (const auto child : { first, entity, last })
            REQUIRE(registry.addChild(oldParent, child).has_value());
        const auto newParent = registry.create("New", math::Float3{ 0.0f, 5.0f, 0.0f }, math::Quat::identity(), math::Float3{ 2.0f });
        const auto worldBefore = aegis::world::globalFromTransforms(registry, entity).location();

        REQUIRE(moveEntity(f.edits(), f.history, entity, newParent, 0).has_value());
        CHECK(f.parentOf(entity) == newParent);
        CHECK(near(aegis::world::globalFromTransforms(registry, entity).location(), worldBefore));
        CHECK(near(registry.get<Transform>(entity).location, math::Float3{ 5.5f, -2.5f, 0.0f }));

        CHECK(f.undo());
        CHECK(f.parentOf(entity) == oldParent);
        CHECK(f.childIds(oldParent) == std::vector{ f.idOf(first), f.idOf(entity), f.idOf(last) });
        CHECK(near(registry.get<Transform>(entity).location, math::Float3{ 1.0f, 0.0f, 0.0f }));

        CHECK(f.redo());
        CHECK(f.parentOf(entity) == newParent);
        CHECK(near(aegis::world::globalFromTransforms(registry, entity).location(), worldBefore));
    }

    TEST_CASE("reordering among the siblings keeps the local Transform")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto parent = registry.create("Parent", math::Float3{ 3.0f, 0.0f, 0.0f });
        const auto a = registry.create("A", math::Float3{ 1.0f, 0.0f, 0.0f });
        const auto b = registry.create("B");
        const auto c = registry.create("C");
        for (const auto child : { a, b, c })
            REQUIRE(registry.addChild(parent, child).has_value());

        REQUIRE(moveEntity(f.edits(), f.history, a, parent, 2).has_value());
        CHECK(f.childIds(parent) == std::vector{ f.idOf(b), f.idOf(c), f.idOf(a) });
        CHECK(near(registry.get<Transform>(a).location, math::Float3{ 1.0f, 0.0f, 0.0f }));
        CHECK(f.undo());
        CHECK(f.childIds(parent) == std::vector{ f.idOf(a), f.idOf(b), f.idOf(c) });
    }

    TEST_CASE("moving beside a sibling places the entity before or after it")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto parent = registry.create("Parent");
        const auto a = registry.create("A");
        const auto b = registry.create("B");
        const auto c = registry.create("C");
        for (const auto child : { a, b, c })
            REQUIRE(registry.addChild(parent, child).has_value());
        const auto other = registry.create("Other");

        REQUIRE(aegis::editor::moveEntityBeside(f.edits(), f.history, a, c, false).has_value());
        CHECK(f.childIds(parent) == std::vector{ f.idOf(b), f.idOf(a), f.idOf(c) });
        REQUIRE(aegis::editor::moveEntityBeside(f.edits(), f.history, a, c, true).has_value());
        CHECK(f.childIds(parent) == std::vector{ f.idOf(b), f.idOf(c), f.idOf(a) });
        REQUIRE(aegis::editor::moveEntityBeside(f.edits(), f.history, other, b, true).has_value());
        CHECK(f.childIds(parent) == std::vector{ f.idOf(b), f.idOf(other), f.idOf(c), f.idOf(a) });
    }

    TEST_CASE("making a child a root entity keeps its world position")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto parent = registry.create("Parent", math::Float3{ 3.0f, 0.0f, 0.0f });
        const auto child = registry.create("Child", math::Float3{ 1.0f, 0.0f, 0.0f });
        REQUIRE(registry.addChild(parent, child).has_value());

        REQUIRE(moveEntity(f.edits(), f.history, child, Entity{}, 0).has_value());
        CHECK_FALSE(f.parentOf(child));
        CHECK(near(registry.get<Transform>(child).location, math::Float3{ 4.0f, 0.0f, 0.0f }));
        CHECK(f.undo());
        CHECK(f.parentOf(child) == parent);
        CHECK(near(registry.get<Transform>(child).location, math::Float3{ 1.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("refuses to move an entity below itself")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto parent = registry.create("Parent");
        const auto child = registry.create("Child");
        REQUIRE(registry.addChild(parent, child).has_value());

        const auto below = moveEntity(f.edits(), f.history, parent, child, 0);
        REQUIRE_FALSE(below.has_value());
        CHECK(below.error().code == aegis::editor::ErrorCode::HierarchyFailed);
        CHECK(below.error().hierarchy == aegis::world::HierarchyError::Cycle);
        CHECK_FALSE(moveEntity(f.edits(), f.history, parent, parent, 0).has_value());
        CHECK(f.parentOf(child) == parent);
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::UndoStack")
{
    TEST_CASE("a field edit of a destroyed entity applies again once undo restored it")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Lamp");
        registry.add<Health>(entity).value = 2.0f; // The edit, already applied
        const auto id = f.idOf(entity);
        f.history.record(aegis::editor::FieldEdit{ .entity = StableId{ id }, .type = "Health", .field = "value", .oldValue = aegis::reflect::Value{ 1.0f }, .newValue = aegis::reflect::Value{ 2.0f } });
        REQUIRE(destroyEntity(f.edits(), f.history, entity).has_value());

        CHECK(f.undo()); // The destroy
        CHECK(f.undo()); // The field edit, on the restored entity
        CHECK(registry.get<Health>(f.find(id)).value == 1.0f);
        CHECK(f.redo());
        CHECK(f.redo());
        CHECK_FALSE(f.find(id));
    }
}

TEST_SUITE("editor::resetFields")
{
    TEST_CASE("undo restores every field in one step and redo resets them again")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Lamp");
        registry.add<Health>(entity).value = 7.0f;
        const auto* health = f.types.find("Health");
        REQUIRE(health);

        REQUIRE(resetFields(f.edits(), f.history, entity, *health).has_value());
        CHECK(registry.get<Health>(entity).value == 100.0f);
        CHECK(f.undo());
        CHECK(registry.get<Health>(entity).value == 7.0f);
        CHECK_FALSE(f.history.canUndo());
        CHECK(f.redo());
        CHECK(registry.get<Health>(entity).value == 100.0f);
    }

    TEST_CASE("resets all fields of a Transform as one edit")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Lamp");
        registry.get<Transform>(entity).location = math::Float3{ 1.0f, 2.0f, 3.0f };
        registry.get<Transform>(entity).scale = math::Float3{ 4.0f };
        const auto* transform = f.types.find("Transform");
        REQUIRE(transform);

        REQUIRE(resetFields(f.edits(), f.history, entity, *transform).has_value());
        CHECK(near(registry.get<Transform>(entity).location, math::Float3{ 0.0f }));
        CHECK(near(registry.get<Transform>(entity).scale, math::Float3{ 1.0f }));
        CHECK(f.undo());
        CHECK(near(registry.get<Transform>(entity).location, math::Float3{ 1.0f, 2.0f, 3.0f }));
        CHECK(near(registry.get<Transform>(entity).scale, math::Float3{ 4.0f }));
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("records nothing for a component that already has its default values")
    {
        Fixture f;
        const auto entity = f.registry().create("Lamp");
        f.registry().add<Health>(entity);
        REQUIRE(resetFields(f.edits(), f.history, entity, *f.types.find("Health")).has_value());
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("resets a script by its index")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Guard");
        REQUIRE(aegis::scripting::attachScript(registry, f.types, entity, "Patrol").has_value());
        auto second = aegis::scripting::attachScript(registry, f.types, entity, "Patrol");
        REQUIRE(second.has_value());
        auto& entries = registry.get<aegis::scripting::Scripts>(entity).entries;
        static_cast<Patrol*>(entries[0].object)->speed = 3.0f;
        static_cast<Patrol*>(entries[1].object)->speed = 4.0f;

        REQUIRE(resetFields(f.edits(), f.history, entity, *f.types.find("Patrol"), 1).has_value());
        CHECK(static_cast<Patrol*>(entries[0].object)->speed == 3.0f);
        CHECK(static_cast<Patrol*>(entries[1].object)->speed == 1.0f);
        CHECK(f.undo());
        CHECK(static_cast<Patrol*>(entries[1].object)->speed == 4.0f);
        CHECK(f.redo());
        CHECK(static_cast<Patrol*>(entries[1].object)->speed == 1.0f);
    }

    TEST_CASE("refuses a missing component and an entity of a scene instance")
    {
        Fixture f;
        const auto entity = f.registry().create("Lamp");
        CHECK_FALSE(resetFields(f.edits(), f.history, entity, *f.types.find("Health")).has_value());
        CHECK_FALSE(resetFields(f.edits(), f.history, entity, *f.types.find("Patrol"), 0).has_value());

        f.registry().add<Health>(entity).value = 2.0f;
        f.registry().add<aegis::serialize::InstanceMember>(entity);
        CHECK_FALSE(resetFields(f.edits(), f.history, entity, *f.types.find("Health")).has_value());
        CHECK(f.registry().get<Health>(entity).value == 2.0f);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("undo of a Reset that changes the deciding field of an instance member brings back the old sizes")
    {
        Fixture f;
        const auto member = shapedMember(f, Shaped{ .form = Form::Round, .radius = 2.0f });
        const auto& shaped = *f.types.find("Shaped");

        REQUIRE(resetFields(f.edits(), f.history, member, shaped).has_value());
        CHECK(f.registry().get<Shaped>(member).form == Form::Square);
        CHECK(shapedOverride(f, member, "shape").has_value());

        CHECK(f.undo());
        CHECK(f.registry().get<Shaped>(member).form == Form::Round);
        CHECK(f.registry().get<Shaped>(member).radius == 2.0f);
        CHECK_FALSE(shapedOverride(f, member, "shape").has_value());
        CHECK_FALSE(shapedOverride(f, member, "radius").has_value());
    }
}

TEST_SUITE("editor::pasteFields")
{
    TEST_CASE("copies a Transform onto another entity as one undo entry")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto from = registry.create("Helmet 1");
        const auto to = registry.create("Helmet 2");
        registry.get<Transform>(from).location = math::Float3{ 1.0f, 2.0f, 3.0f };
        registry.get<Transform>(from).scale = math::Float3{ 2.0f };
        registry.get<Transform>(to).location = math::Float3{ 9.0f };
        const auto* transform = f.types.find("Transform");
        REQUIRE(transform);

        const auto text = componentToText(*transform, &registry.get<Transform>(from));
        REQUIRE(text.has_value());
        REQUIRE(pasteFields(f.edits(), f.history, to, *transform, std::nullopt, *text).has_value());
        CHECK(near(registry.get<Transform>(to).location, math::Float3{ 1.0f, 2.0f, 3.0f }));
        CHECK(near(registry.get<Transform>(to).scale, math::Float3{ 2.0f }));

        CHECK(f.undo());
        CHECK(near(registry.get<Transform>(to).location, math::Float3{ 9.0f }));
        CHECK(near(registry.get<Transform>(to).scale, math::Float3{ 1.0f }));
        CHECK_FALSE(f.history.canUndo());
        CHECK(f.redo());
        CHECK(near(registry.get<Transform>(to).location, math::Float3{ 1.0f, 2.0f, 3.0f }));
    }

    TEST_CASE("pastes a script onto another script of its type")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Guard");
        REQUIRE(aegis::scripting::attachScript(registry, f.types, entity, "Patrol").has_value());
        REQUIRE(aegis::scripting::attachScript(registry, f.types, entity, "Patrol").has_value());
        auto& entries = registry.get<aegis::scripting::Scripts>(entity).entries;
        static_cast<Patrol*>(entries[0].object)->speed = 6.0f;
        const auto* patrol = f.types.find("Patrol");
        const auto text = componentToText(*patrol, entries[0].object);
        REQUIRE(text.has_value());

        REQUIRE(pasteFields(f.edits(), f.history, entity, *patrol, 1, *text).has_value());
        CHECK(static_cast<Patrol*>(entries[1].object)->speed == 6.0f);
        CHECK(f.undo());
        CHECK(static_cast<Patrol*>(entries[1].object)->speed == 1.0f);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("rejects text of another type without changing anything")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Lamp");
        registry.add<Health>(entity);
        const auto text = componentToText(*f.types.find("Transform"), &registry.get<Transform>(entity));
        REQUIRE(text.has_value());

        CHECK_FALSE(pasteFields(f.edits(), f.history, entity, *f.types.find("Health"), std::nullopt, *text).has_value());
        CHECK_FALSE(pasteFields(f.edits(), f.history, entity, *f.types.find("Health"), std::nullopt, "not a component").has_value());
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("refuses an entity of a scene instance")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Lamp");
        registry.add<Health>(entity).value = 5.0f;
        const auto text = componentToText(*f.types.find("Health"), &registry.get<Health>(entity));
        REQUIRE(text.has_value());
        registry.get<Health>(entity).value = 1.0f;
        registry.add<aegis::serialize::InstanceMember>(entity);

        CHECK_FALSE(pasteFields(f.edits(), f.history, entity, *f.types.find("Health"), std::nullopt, *text).has_value());
        CHECK(registry.get<Health>(entity).value == 1.0f);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("undo of a Paste that changes the deciding field of an instance member leaves no override of the pasted sizes")
    {
        Fixture f;
        const auto member = shapedMember(f, Shaped{ .form = Form::Square, .side = 4.0f });
        const auto& shaped = *f.types.find("Shaped");
        const Shaped round{ .form = Form::Round, .radius = 3.0f };
        const auto text = componentToText(shaped, &round);
        REQUIRE(text.has_value());

        REQUIRE(pasteFields(f.edits(), f.history, member, shaped, std::nullopt, *text).has_value());
        CHECK(f.registry().get<Shaped>(member).form == Form::Round);
        CHECK(f.registry().get<Shaped>(member).radius == 3.0f);
        CHECK(shapedOverride(f, member, "radius").has_value());

        CHECK(f.undo());
        CHECK(f.registry().get<Shaped>(member).form == Form::Square);
        CHECK(f.registry().get<Shaped>(member).side == 4.0f);
        CHECK_FALSE(shapedOverride(f, member, "shape").has_value());
        CHECK_FALSE(shapedOverride(f, member, "side").has_value());
        CHECK_FALSE(shapedOverride(f, member, "radius").has_value());
    }
}

TEST_SUITE("editor::editField")
{
    TEST_CASE("a field set while its widget stays active is one entry that undo and redo replay")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Lamp");
        registry.add<Health>(entity).value = 10.0f;
        const auto& health = *f.types.find("Health");

        REQUIRE(editField(f.edits(), f.history, entity, health, std::nullopt, "value", aegis::reflect::Value{ 11.0f }, true).has_value());
        REQUIRE(editField(f.edits(), f.history, entity, health, std::nullopt, "value", aegis::reflect::Value{ 12.0f }, true).has_value());
        REQUIRE(editField(f.edits(), f.history, entity, health, std::nullopt, "value", aegis::reflect::Value{ 13.0f }, true).has_value());
        f.history.seal(); // The widget is released
        CHECK(registry.get<Health>(entity).value == 13.0f);

        CHECK(f.undo());
        CHECK(registry.get<Health>(entity).value == 10.0f);
        CHECK_FALSE(f.history.canUndo());
        CHECK(f.redo());
        CHECK(registry.get<Health>(entity).value == 13.0f);
    }

    TEST_CASE("undo of a field that decides about others brings back their values")
    {
        Fixture f;
        registerShaped(f.types);
        auto& registry = f.registry();
        const auto entity = registry.create("Block");
        registry.add<Shaped>(entity, Shaped{ .form = Form::Square, .side = 4.0f });
        const auto& shaped = *f.types.find("Shaped");

        REQUIRE(editField(f.edits(), f.history, entity, shaped, std::nullopt, "shape", aegis::reflect::Value{ std::int64_t{ 1 } }).has_value());
        CHECK(registry.get<Shaped>(entity).form == Form::Round);
        CHECK(registry.get<Shaped>(entity).radius == 0.5f);
        REQUIRE(editField(f.edits(), f.history, entity, shaped, std::nullopt, "radius", aegis::reflect::Value{ 2.0f }).has_value());

        CHECK(f.undo());
        CHECK(registry.get<Shaped>(entity).radius == 0.5f);
        CHECK(f.undo());
        CHECK(registry.get<Shaped>(entity).form == Form::Square);
        CHECK(registry.get<Shaped>(entity).side == 4.0f);
        CHECK(f.redo());
        CHECK(registry.get<Shaped>(entity).form == Form::Round);
        CHECK(f.redo());
        CHECK(registry.get<Shaped>(entity).radius == 2.0f);
    }

    TEST_CASE("undo of a field that decides about others on an instance member brings back their values")
    {
        Fixture f;
        const auto member = shapedMember(f, Shaped{ .form = Form::Square, .side = 4.0f });
        const auto& shaped = *f.types.find("Shaped");

        REQUIRE(editField(f.edits(), f.history, member, shaped, std::nullopt, "shape", aegis::reflect::Value{ std::int64_t{ 1 } }).has_value());
        CHECK(f.registry().get<Shaped>(member).form == Form::Round);

        CHECK(f.undo());
        CHECK(f.registry().get<Shaped>(member).form == Form::Square);
        CHECK(f.registry().get<Shaped>(member).side == 4.0f);
        CHECK_FALSE(shapedOverride(f, member, "shape").has_value());
        CHECK_FALSE(shapedOverride(f, member, "side").has_value());
        CHECK_FALSE(shapedOverride(f, member, "radius").has_value());
    }

    TEST_CASE("undo of a field that decides about others on an instance member brings back their overrides")
    {
        Fixture f;
        const auto member = shapedMember(f, Shaped{ .form = Form::Square, .side = 4.0f });
        const auto& shaped = *f.types.find("Shaped");
        REQUIRE(editField(f.edits(), f.history, member, shaped, std::nullopt, "side", aegis::reflect::Value{ 7.0f }).has_value());
        REQUIRE(shapedOverride(f, member, "side") == aegis::reflect::Value{ 7.0f });

        REQUIRE(editField(f.edits(), f.history, member, shaped, std::nullopt, "shape", aegis::reflect::Value{ std::int64_t{ 1 } }).has_value());
        CHECK(f.undo());
        CHECK(f.registry().get<Shaped>(member).form == Form::Square);
        CHECK(f.registry().get<Shaped>(member).side == 7.0f);
        CHECK(shapedOverride(f, member, "side") == aegis::reflect::Value{ 7.0f });
        CHECK_FALSE(shapedOverride(f, member, "shape").has_value());

        // The reset sizes are what the scene's values and the overrides give; the inactive side keeps its override
        CHECK(f.redo());
        CHECK(f.registry().get<Shaped>(member).form == Form::Round);
        CHECK(f.registry().get<Shaped>(member).radius == 0.5f);
        CHECK(shapedOverride(f, member, "shape").has_value());
        CHECK(shapedOverride(f, member, "side") == aegis::reflect::Value{ 7.0f });
        CHECK_FALSE(shapedOverride(f, member, "radius").has_value());
    }

    TEST_CASE("picking the overridden shape an instance member already has records nothing")
    {
        Fixture f;
        const auto member = shapedMember(f, Shaped{ .form = Form::Square, .side = 4.0f });
        const auto& shaped = *f.types.find("Shaped");
        REQUIRE(editField(f.edits(), f.history, member, shaped, std::nullopt, "shape", aegis::reflect::Value{ std::int64_t{ 1 } }).has_value());

        REQUIRE(editField(f.edits(), f.history, member, shaped, std::nullopt, "shape", aegis::reflect::Value{ std::int64_t{ 1 } }).has_value());
        CHECK(f.undo());
        CHECK(f.registry().get<Shaped>(member).form == Form::Square);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("an edit after the widget was released is an entry of its own")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Lamp");
        registry.add<Health>(entity).value = 10.0f;
        const auto& health = *f.types.find("Health");

        REQUIRE(editField(f.edits(), f.history, entity, health, std::nullopt, "value", aegis::reflect::Value{ 11.0f }, true).has_value());
        f.history.seal();
        REQUIRE(editField(f.edits(), f.history, entity, health, std::nullopt, "value", aegis::reflect::Value{ 12.0f }).has_value());

        CHECK(f.undo());
        CHECK(registry.get<Health>(entity).value == 11.0f);
        CHECK(f.undo());
        CHECK(registry.get<Health>(entity).value == 10.0f);
    }

    TEST_CASE("an entity reference set on two entities is one entry that undo and redo replay")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto gate = registry.create("Gate");
        const auto door = registry.create("Door");
        const auto left = f.sensor("Left", gate);
        const auto right = f.sensor("Right", gate);
        const std::array entities{ left, right };
        const auto doorId = f.idOf(door);

        REQUIRE(editField(f.edits(), f.history, entities, *f.types.find("Sensor"), std::nullopt, "target", aegis::reflect::Value{ doorId }, aegis::editor::VectorElements::All).has_value());
        CHECK(f.targetOf(left) == doorId);
        CHECK(f.targetOf(right) == doorId);

        CHECK(f.undo());
        CHECK(f.targetOf(left) == f.idOf(gate));
        CHECK(f.targetOf(right) == f.idOf(gate));
        CHECK_FALSE(f.history.canUndo());
        CHECK(f.redo());
        CHECK(f.targetOf(left) == doorId);
        CHECK(f.targetOf(right) == doorId);
    }

    TEST_CASE("sets a field of a script by its index")
    {
        Fixture f;
        const auto entity = f.registry().create("Guard");
        REQUIRE(attachScript(f.edits(), f.history, entity, *f.types.find("Wander")).has_value());
        REQUIRE(attachScript(f.edits(), f.history, entity, *f.types.find("Wander")).has_value());
        const auto& entries = f.registry().get<aegis::scripting::Scripts>(entity).entries;

        REQUIRE(editField(f.edits(), f.history, entity, *f.types.find("Wander"), 1, "radius", aegis::reflect::Value{ 8.0f }).has_value());
        CHECK(static_cast<Wander*>(entries[0].script.get())->radius == 5.0f);
        CHECK(static_cast<Wander*>(entries[1].script.get())->radius == 8.0f);
        CHECK(f.undo());
        CHECK(static_cast<Wander*>(entries[1].script.get())->radius == 5.0f);
    }

    TEST_CASE("the edits of several entities reach one entity's script through scriptIndex")
    {
        Fixture f;
        const auto entity = f.registry().create("Guard");
        const auto& wander = *f.types.find("Wander");
        REQUIRE(attachScript(f.edits(), f.history, entity, wander).has_value());
        REQUIRE(attachScript(f.edits(), f.history, entity, wander).has_value());
        const auto& entries = f.registry().get<aegis::scripting::Scripts>(entity).entries;
        const auto radius = [&entries](std::size_t index) { return static_cast<Wander*>(entries[index].script.get())->radius; };
        const std::array entities{ entity };

        REQUIRE(editField(f.edits(), f.history, entities, wander, 1, "radius", aegis::reflect::Value{ 8.0f }, aegis::editor::VectorElements::All).has_value());
        CHECK(radius(0) == 5.0f);
        CHECK(radius(1) == 8.0f);

        const auto text = componentToText(wander, entries[1].object);
        REQUIRE(text.has_value());
        REQUIRE(resetFields(f.edits(), f.history, entities, wander, 1).has_value());
        CHECK(radius(1) == 5.0f);

        REQUIRE(pasteFields(f.edits(), f.history, entities, wander, 1, *text).has_value());
        CHECK(radius(0) == 5.0f);
        CHECK(radius(1) == 8.0f);

        // Each was that entity's own edit
        CHECK(f.undo());
        CHECK(radius(1) == 5.0f);
        CHECK(f.undo());
        CHECK(radius(1) == 8.0f);
        CHECK(f.undo());
        CHECK(radius(1) == 5.0f);
    }

    TEST_CASE("a vector element set on two entities' scripts of one index keeps each script's other elements")
    {
        Fixture f;
        auto registered = aegis::scripting::registerScript<Drift>(f.types, "Drift");
        REQUIRE(registered.has_value());
        registered->field("offset", &Drift::offset);
        const auto& drift = *f.types.find("Drift");
        const auto a = f.registry().create("A");
        const auto b = f.registry().create("B");
        for (const auto entity : { a, b })
        {
            REQUIRE(attachScript(f.edits(), f.history, entity, drift).has_value());
            REQUIRE(attachScript(f.edits(), f.history, entity, drift).has_value());
        }
        const auto offset = [&f](Entity entity, std::size_t index) -> math::Float3& {
            return static_cast<Drift*>(f.registry().get<aegis::scripting::Scripts>(entity).entries[index].script.get())->offset;
        };
        offset(a, 1) = { 1.0f, 2.0f, 3.0f };
        offset(b, 1) = { 1.0f, 4.0f, 0.0f };
        const std::array entities{ a, b };

        // x of the active entity's second script changed: y and z are each script's own, and the first scripts stay
        REQUIRE(editField(f.edits(), f.history, entities, drift, 1, "offset", aegis::reflect::Value{ math::Float3{ 9.0f, 2.0f, 3.0f } }, aegis::editor::VectorElements::X).has_value());
        CHECK(offset(a, 1) == math::Float3{ 9.0f, 2.0f, 3.0f });
        CHECK(offset(b, 1) == math::Float3{ 9.0f, 4.0f, 0.0f });
        CHECK(offset(a, 0) == math::Float3{});
        CHECK(offset(b, 0) == math::Float3{});
        CHECK(f.history.nextUndoTitle() == "Edit Drift.offset on 2 entities");

        // One entry for both
        CHECK(f.undo());
        CHECK(offset(a, 1) == math::Float3{ 1.0f, 2.0f, 3.0f });
        CHECK(offset(b, 1) == math::Float3{ 1.0f, 4.0f, 0.0f });
    }

    TEST_CASE("refuses an unknown field, a missing component and an entity of a scene instance")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto entity = registry.create("Lamp");
        const auto& health = *f.types.find("Health");
        CHECK_FALSE(editField(f.edits(), f.history, entity, health, std::nullopt, "value", aegis::reflect::Value{ 1.0f }).has_value());
        registry.add<Health>(entity).value = 10.0f;
        CHECK_FALSE(editField(f.edits(), f.history, entity, health, std::nullopt, "armor", aegis::reflect::Value{ 1.0f }).has_value());
        registry.add<aegis::serialize::InstanceMember>(entity);
        CHECK_FALSE(editField(f.edits(), f.history, entity, health, std::nullopt, "value", aegis::reflect::Value{ 1.0f }).has_value());
        CHECK(registry.get<Health>(entity).value == 10.0f);
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::TransformDrag")
{
    auto movedTo(const math::Float3& location) -> Transform
    {
        Transform transform;
        transform.location = location;
        return transform;
    }

    TEST_CASE("a drag of several steps and entities is one undo entry")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto a = registry.create("A");
        const auto b = registry.create("B");
        registry.get<Transform>(b).location = math::Float3{ 5.0f, 0.0f, 0.0f };
        const std::array entities{ a, b };

        TransformDrag drag{ f.edits(), entities, "Move" };
        for (float step = 1.0f; step <= 3.0f; step += 1.0f)
        {
            REQUIRE(drag.update(f.edits(), a, movedTo(math::Float3{ 0.0f, step, 0.0f })).has_value());
            REQUIRE(drag.update(f.edits(), b, movedTo(math::Float3{ 5.0f, step, 0.0f })).has_value());
        }
        CHECK_FALSE(f.history.canUndo()); // Nothing is recorded before the drag ends
        drag.end(f.edits(), f.history);
        CHECK(f.history.nextUndoTitle() == "Move 2 entities");

        CHECK(f.undo());
        CHECK(near(registry.get<Transform>(a).location, math::Float3{ 0.0f }));
        CHECK(near(registry.get<Transform>(b).location, math::Float3{ 5.0f, 0.0f, 0.0f }));
        CHECK_FALSE(f.history.canUndo());
        CHECK(f.redo());
        CHECK(near(registry.get<Transform>(a).location, math::Float3{ 0.0f, 3.0f, 0.0f }));
        CHECK(near(registry.get<Transform>(b).location, math::Float3{ 5.0f, 3.0f, 0.0f }));
    }

    TEST_CASE("a drag that ends where it started records nothing")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto a = registry.create("A");
        const auto b = registry.create("B");
        const std::array entities{ a, b };

        TransformDrag drag{ f.edits(), entities, "Move" };
        REQUIRE(drag.update(f.edits(), a, movedTo(math::Float3{ 1.0f, 0.0f, 0.0f })).has_value());
        REQUIRE(drag.update(f.edits(), a, movedTo(math::Float3{ 0.0f })).has_value());
        drag.end(f.edits(), f.history);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("refuses an entity that is not part of the drag")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto a = registry.create("A");
        const auto other = registry.create("Other");
        const std::array entities{ a };

        TransformDrag drag{ f.edits(), entities, "Move" };
        CHECK_FALSE(drag.update(f.edits(), other, movedTo(math::Float3{ 1.0f })).has_value());
        CHECK(near(registry.get<Transform>(other).location, math::Float3{ 0.0f }));
        drag.end(f.edits(), f.history);
        CHECK_FALSE(f.history.canUndo());
    }

    // The Transform of a child that starts with 'local' below 'parent', after the gizmo dragged it: in each of a few steps
    // its world matrix is 'change' of the one before, as the next frame's gizmo starts from what the last one wrote.
    auto dragChild(Fixture & f, const Transform& parent, const Transform& local, DragKind kind, const math::Float4x4& change) -> Transform
    {
        auto& registry = f.registry();
        const auto holder = registry.create("Parent");
        const auto child = registry.create("Child");
        REQUIRE(registry.setParent(child, holder).has_value());
        registry.get<Transform>(holder) = parent;
        registry.get<Transform>(child) = local;
        const std::array entities{ child };

        TransformDrag drag{ f.edits(), entities, "Drag" };
        const auto parentGlobal = aegis::world::globalFromTransforms(registry, holder);
        for (int step = 0; step < 3; ++step)
        {
            const auto start = drag.start(registry.get<StableId>(child));
            REQUIRE(start.has_value());
            const auto world = change * aegis::world::globalFromTransforms(registry, child).matrix;
            REQUIRE(drag.update(f.edits(), child, draggedTransform(kind, *start, parentGlobal, world)).has_value());
        }
        drag.end(f.edits(), f.history);

        const auto dragged = registry.get<Transform>(child);
        CHECK(f.undo());
        CHECK(registry.get<Transform>(child).location == local.location);
        CHECK(registry.get<Transform>(child).rotation == local.rotation);
        CHECK(registry.get<Transform>(child).scale == local.scale);
        CHECK_FALSE(f.history.canUndo());
        return dragged;
    }

    auto turned(float angle) -> math::Quat
    {
        return math::Quat::fromAxisAngle(math::normalize(math::Float3{ 0.3f, -0.5f, 1.0f }), angle);
    }

    TEST_CASE("a move leaves the rotation and scale of a scaled child of a rotated parent bit for bit")
    {
        Fixture f;
        const Transform parent{ .location = { 1.0f, 2.0f, 3.0f }, .rotation = turned(0.7f) };
        const Transform local{ .location = { 0.5f, 0.0f, 0.0f }, .scale = math::Float3{ 1.5f } };

        const auto dragged = dragChild(f, parent, local, DragKind::Move, movedTo(math::Float3{ 1.0f, 0.0f, -2.0f }).matrix());

        CHECK(dragged.rotation == local.rotation);
        CHECK(dragged.scale == local.scale);
        const auto moved = math::inverse(parent.rotation) * math::Float3{ 3.0f, 0.0f, -6.0f };
        CHECK(near(dragged.location, local.location + moved));
    }

    TEST_CASE("a scale leaves the rotation of a rotated child bit for bit")
    {
        Fixture f;
        const Transform parent{ .location = { 1.0f, 2.0f, 3.0f }, .rotation = turned(0.7f) };
        const Transform local{ .rotation = turned(-1.1f), .scale = math::Float3{ 1.5f } };

        // About the child, whose own location is its parent's
        const auto change = movedTo(parent.location).matrix() * Transform{ .scale = math::Float3{ 2.0f } }.matrix() * movedTo(-parent.location).matrix();
        const auto dragged = dragChild(f, parent, local, DragKind::Scale, change);

        CHECK(dragged.rotation == local.rotation);
        CHECK(near(dragged.scale, math::Float3{ 12.0f }));
        CHECK(near(dragged.location, local.location));
    }

    TEST_CASE("a rotation leaves the scale of a scaled child bit for bit, and turns it around a point elsewhere")
    {
        Fixture f;
        const Transform parent{ .rotation = turned(0.7f) };
        const Transform local{ .location = { 2.0f, 0.0f, 0.0f }, .rotation = turned(0.4f), .scale = { 1.5f, 0.3f, 2.1f } };

        // About the origin: another root of the selection turns around the active one
        const auto turn = turned(0.2f);
        const auto dragged = dragChild(f, parent, local, DragKind::Rotate, Transform{ .rotation = turn }.matrix());

        CHECK(dragged.scale == local.scale);
        const auto whole = math::inverse(parent.rotation) * turn * turn * turn * parent.rotation;
        CHECK(near(dragged.location, whole * local.location));
        CHECK(near(dragged.rotation * math::Float3{ 1.0f, 0.0f, 0.0f }, whole * local.rotation * math::Float3{ 1.0f, 0.0f, 0.0f }));
        CHECK(near(dragged.rotation * math::Float3{ 0.0f, 0.0f, 1.0f }, whole * local.rotation * math::Float3{ 0.0f, 0.0f, 1.0f }));
    }

    TEST_CASE("a scale or rotation keeps the mirrored axes of the start")
    {
        // The decomposition gives every mirror back as a negative x scale and another rotation
        for (const auto& mirror : { math::Float3{ -1.0f, 1.0f, 1.0f }, math::Float3{ 1.0f, -1.0f, 1.0f }, math::Float3{ 1.0f, 1.0f, -1.0f }, math::Float3{ -1.0f, -1.0f, 1.0f }, math::Float3{ -1.0f } })
        {
            CAPTURE(mirror.x);
            CAPTURE(mirror.y);
            CAPTURE(mirror.z);
            const Transform parent{ .rotation = turned(0.7f), .scale = math::Float3{ -2.0f, 2.0f, 2.0f } };
            const Transform local{ .rotation = turned(0.4f), .scale = mirror * math::Float3{ 1.5f, 0.3f, 2.1f } };

            Fixture scaling;
            const auto scaled = dragChild(scaling, parent, local, DragKind::Scale, Transform{ .scale = math::Float3{ 2.0f } }.matrix());
            CHECK(scaled.rotation == local.rotation);
            CHECK(near(scaled.scale, local.scale * 8.0f));

            Fixture turning;
            const auto turn = turned(0.2f);
            const auto rotated = dragChild(turning, parent, local, DragKind::Rotate, Transform{ .rotation = turn }.matrix());
            CHECK(rotated.scale == local.scale);
            const auto expected = Transform{ .rotation = turn * turn * turn }.matrix() * parent.matrix() * local.matrix();
            const auto world = parent.matrix() * rotated.matrix();
            for (std::size_t axis = 0; axis < 3; ++axis)
                CHECK(near(math::Float3{ world.column(axis) }, math::Float3{ expected.column(axis) }));
        }
    }

    TEST_CASE("a move keeps the rotation and scale of a child its parent shears")
    {
        Fixture f;
        const Transform parent{ .scale = { 1.0f, 4.0f, 1.0f } };
        const Transform local{ .rotation = turned(0.9f), .scale = { 1.0f, 2.0f, 3.0f } };

        const auto dragged = dragChild(f, parent, local, DragKind::Move, movedTo(math::Float3{ 0.0f, 4.0f, 0.0f }).matrix());

        CHECK(dragged.rotation == local.rotation);
        CHECK(dragged.scale == local.scale);
        CHECK(near(dragged.location, math::Float3{ 0.0f, 3.0f, 0.0f }));
    }

    TEST_CASE("has no start for an entity that is not part of the drag")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto a = registry.create("A");
        const auto other = registry.create("Other");
        const std::array entities{ a };

        const TransformDrag drag{ f.edits(), entities, "Move" };
        CHECK(drag.start(registry.get<StableId>(a)).has_value());
        CHECK_FALSE(drag.start(registry.get<StableId>(other)).has_value());
    }
}
