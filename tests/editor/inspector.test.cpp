#include <doctest/doctest.h>
// aegis.world exports EnTT, which hides these from its importers with Clang (AGENTS.md, "import std")
#include <string_view>

import std;
import aegis.editor.core;
import aegis.math;
import aegis.reflect;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::editor::addableComponents;
using aegis::editor::addComponent;
using aegis::editor::applyEdits;
using aegis::editor::componentSections;
using aegis::editor::componentToText;
using aegis::editor::creatableComponents;
using aegis::editor::editField;
using aegis::editor::EditSide;
using aegis::editor::EditWorld;
using aegis::editor::filterTypes;
using aegis::editor::inactiveFields;
using aegis::editor::mixedFields;
using aegis::editor::pasteFields;
using aegis::editor::removeComponent;
using aegis::editor::resetFields;
using aegis::editor::scriptTypes;
using aegis::editor::setField;
using aegis::editor::sharedComponents;
using aegis::editor::UndoStack;
using aegis::editor::VectorElements;
using aegis::editor::writeComponent;
using aegis::reflect::TypeInfo;
using aegis::reflect::TypeRegistry;
using aegis::world::World;

// A game's own component and script: registered like the built-in ones, with no editor code.
struct Health
{
    float value{ 100.0f };
};

struct NoDefault
{
    explicit NoDefault(int value) :
        value{ value }
    {
    }
    int value;
};

struct Patrol
{
    float speed{ 1.0f };
};

// A game's state, kept outside its worlds: no entity has it, so no menu offers it
struct RunState
{
    float seconds{ 0.0f };
};

auto registerGame(TypeRegistry& types) -> void
{
    REQUIRE(aegis::world::registerComponents(types).has_value());
    auto health = aegis::world::registerComponent<Health>(types, "Health");
    REQUIRE(health.has_value());
    health->category("Gameplay").field("value", &Health::value);
    auto patrol = types.script<Patrol>("Patrol");
    REQUIRE(patrol.has_value());
    patrol->field("speed", &Patrol::speed);
}

auto names(std::span<const TypeInfo* const> types) -> std::vector<std::string>
{
    std::vector<std::string> result;
    for (const auto* type : types)
        result.push_back(type->name);
    return result;
}

auto contains(const std::vector<std::string>& names, std::string_view name) -> bool
{
    return std::ranges::find(names, name) != names.end();
}

auto sectionNames(const TypeRegistry& types, World& world, aegis::world::Entity entity) -> std::vector<std::string>
{
    std::vector<std::string> result;
    for (const auto& section : componentSections(types, world.registry(), entity))
        result.push_back(section.type->name);
    return result;
}
}

TEST_SUITE("editor::componentSections")
{
    TEST_CASE("lists the registered components an entity has, Transform first")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        registry.add<aegis::PointLight>(entity);
        registry.add<Health>(entity);

        CHECK(sectionNames(types, world, entity) == std::vector<std::string>{ "Transform", "PointLight", "Health" });
    }

    TEST_CASE("points each section at the entity's component")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        auto& health = registry.add<Health>(entity);

        const auto sections = componentSections(types, registry, entity);
        const auto it = std::ranges::find_if(sections, [](const auto& section) { return section.type->name == "Health"; });
        REQUIRE(it != sections.end());
        CHECK(it->object == &health);
    }

    TEST_CASE("leaves out unregistered components")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        const auto entity = world.registry().create("Named");

        // Name, StableId, GlobalTransform and the hierarchy links are the entity's own, not registered
        CHECK(sectionNames(types, world, entity) == std::vector<std::string>{ "Transform" });
    }
}

TEST_SUITE("editor::addableComponents")
{
    TEST_CASE("offers a game's component with no editor code")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        const auto entity = world.registry().create();

        const auto offered = names(addableComponents(types, world.registry(), entity));
        CHECK(contains(offered, "Health"));
        CHECK(contains(offered, "PointLight"));
        CHECK_FALSE(contains(offered, "Patrol")); // A script: the Add Script menu's
    }

    TEST_CASE("leaves out required components and those the entity has")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        registry.add<Health>(entity);

        const auto offered = names(addableComponents(types, registry, entity));
        CHECK_FALSE(contains(offered, "Transform"));
        CHECK_FALSE(contains(offered, "Health"));
    }

    TEST_CASE("leaves out a singleton another entity has")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        CHECK(contains(names(addableComponents(types, registry, entity)), "Sky"));

        registry.add<aegis::Sky>(registry.create());
        CHECK_FALSE(contains(names(addableComponents(types, registry, entity)), "Sky"));
    }

    TEST_CASE("leaves out a component that cannot be created")
    {
        TypeRegistry types;
        registerGame(types);
        REQUIRE(aegis::world::registerComponent<NoDefault>(types, "NoDefault").has_value());
        World world;
        const auto entity = world.registry().create();

        CHECK_FALSE(contains(names(addableComponents(types, world.registry(), entity)), "NoDefault"));
    }

    TEST_CASE("creatableComponents offers the components for a new entity, without the required ones and a taken singleton")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();

        auto offered = names(creatableComponents(types, registry));
        CHECK(contains(offered, "Health"));
        CHECK(contains(offered, "PointLight"));
        CHECK(contains(offered, "Sky"));
        CHECK_FALSE(contains(offered, "Transform"));
        CHECK_FALSE(contains(offered, "Patrol"));

        registry.add<aegis::Sky>(registry.create());
        offered = names(creatableComponents(types, registry));
        CHECK_FALSE(contains(offered, "Sky"));
        CHECK(contains(offered, "Health"));
    }

    TEST_CASE("sorts by category, then by name")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        const auto entity = world.registry().create();

        const auto offered = addableComponents(types, world.registry(), entity);
        CHECK(std::ranges::is_sorted(offered, [](const TypeInfo* a, const TypeInfo* b) {
            return std::tuple{ std::string_view{ a->meta.category }, a->displayName() } < std::tuple{ std::string_view{ b->meta.category }, b->displayName() };
        }));
    }
}

TEST_SUITE("editor::scriptTypes")
{
    TEST_CASE("lists the registered scripts only")
    {
        TypeRegistry types;
        registerGame(types);
        CHECK(names(scriptTypes(types)) == std::vector<std::string>{ "Patrol" });
    }

    TEST_CASE("game state is in none of the inspector's lists")
    {
        TypeRegistry types;
        registerGame(types);
        REQUIRE(types.gameState<RunState>("RunState").has_value());
        World world;
        const auto entity = world.registry().create();
        CHECK_FALSE(contains(names(scriptTypes(types)), "RunState"));
        CHECK_FALSE(contains(names(addableComponents(types, world.registry(), entity)), "RunState"));
        CHECK_FALSE(contains(names(creatableComponents(types, world.registry())), "RunState"));
        CHECK_FALSE(contains(sectionNames(types, world, entity), "RunState"));
    }
}

TEST_SUITE("editor::filterTypes")
{
    TEST_CASE("keeps every type for an empty filter")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        const auto entity = world.registry().create();
        const auto addable = addableComponents(types, world.registry(), entity);
        CHECK(names(filterTypes(addable, "")) == names(addable));
    }

    TEST_CASE("matches the display name, the registered name and the category, ignoring case")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        const auto entity = world.registry().create();
        const auto addable = addableComponents(types, world.registry(), entity);

        CHECK(names(filterTypes(addable, "hEAl")) == std::vector<std::string>{ "Health" });
        CHECK(names(filterTypes(addable, "gameplay")) == std::vector<std::string>{ "Health" });
        CHECK(filterTypes(addable, "no such type").empty());
        // Scripts are filtered the same way
        CHECK(names(filterTypes(scriptTypes(types), "PATR")) == std::vector<std::string>{ "Patrol" });
    }
}

TEST_SUITE("editor::addComponent")
{
    TEST_CASE("gives the entity a default instance")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();

        REQUIRE(addComponent(*types.find<Health>(), registry, entity).has_value());
        REQUIRE(registry.has<Health>(entity));
        CHECK(registry.get<Health>(entity).value == 100.0f);
    }

    TEST_CASE("adds a tag")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();

        REQUIRE(addComponent(*types.find<aegis::DynamicTag>(), registry, entity).has_value());
        CHECK(registry.has<aegis::DynamicTag>(entity));
    }

    TEST_CASE("fails for a script")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        const auto entity = world.registry().create();

        const auto added = addComponent(*types.find<Patrol>(), world.registry(), entity);
        REQUIRE_FALSE(added.has_value());
        CHECK(added.error().code == aegis::reflect::ErrorCode::WrongCategory);
    }

    TEST_CASE("fails for a component that cannot be created")
    {
        TypeRegistry types;
        registerGame(types);
        REQUIRE(aegis::world::registerComponent<NoDefault>(types, "NoDefault").has_value());
        World world;
        const auto entity = world.registry().create();

        const auto added = addComponent(*types.find<NoDefault>(), world.registry(), entity);
        REQUIRE_FALSE(added.has_value());
        CHECK(added.error().code == aegis::reflect::ErrorCode::NotConstructible);
    }
}

TEST_SUITE("editor::removeComponent")
{
    TEST_CASE("removes an optional component")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        registry.add<Health>(entity);

        CHECK(removeComponent(*types.find<Health>(), registry, entity));
        CHECK_FALSE(registry.has<Health>(entity));
        CHECK_FALSE(removeComponent(*types.find<Health>(), registry, entity));
    }

    TEST_CASE("keeps a required component")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();

        CHECK_FALSE(removeComponent(*types.find<aegis::Transform>(), registry, entity));
        CHECK(registry.has<aegis::Transform>(entity));
    }
}

TEST_SUITE("editor::setField")
{
    TEST_CASE("writes the value through the field")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        auto& health = registry.add<Health>(entity);
        const auto& type = *types.find<Health>();

        REQUIRE(setField(type, *type.findField("value"), registry, entity, &health, aegis::reflect::Value{ 42.0f }).has_value());
        CHECK(health.value == 42.0f);
    }

    TEST_CASE("marks a static entity's moved Transform static-dirty")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        registry.remove<aegis::StaticDirtyTag>(entity); // A new entity is marked
        const auto& type = *types.find<aegis::Transform>();

        auto& transform = registry.get<aegis::Transform>(entity);
        REQUIRE(setField(type, *type.findField("location"), registry, entity, &transform, aegis::reflect::Value{ math::Float3{ 1.0f, 2.0f, 3.0f } }).has_value());
        CHECK(transform.location.x == 1.0f);
        CHECK(transform.location.z == 3.0f);
        CHECK(registry.has<aegis::StaticDirtyTag>(entity));
    }

    TEST_CASE("prepares the written component before its change hook")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        registry.remove<aegis::StaticDirtyTag>(entity); // A new entity is marked
        const auto& type = *types.find<aegis::Transform>();
        auto& transform = registry.get<aegis::Transform>(entity);

        bool dirtyWhenPrepared = true;
        const auto prepare = [&](const TypeInfo& prepared, void* object) {
            CHECK(&prepared == &type);
            CHECK(object == &transform);
            dirtyWhenPrepared = registry.has<aegis::StaticDirtyTag>(entity);
        };
        REQUIRE(setField(type, *type.findField("scale"), registry, entity, &transform, aegis::reflect::Value{ math::Float3{ 2.0f } }, prepare).has_value());
        CHECK_FALSE(dirtyWhenPrepared);
        CHECK(registry.has<aegis::StaticDirtyTag>(entity));
    }

    TEST_CASE("writes nothing for a value of the wrong kind")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        auto& health = registry.add<Health>(entity);
        const auto& type = *types.find<Health>();

        const auto written = setField(type, *type.findField("value"), registry, entity, &health, aegis::reflect::Value{ std::string{ "full" } });
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error().code == aegis::reflect::ErrorCode::TypeMismatch);
        CHECK(health.value == 100.0f);
    }

    TEST_CASE("writes a script's field, which has no change hook")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        Patrol patrol;
        const auto& type = *types.find<Patrol>();

        REQUIRE(setField(type, *type.findField("speed"), registry, entity, &patrol, aegis::reflect::Value{ 3.0f }).has_value());
        CHECK(patrol.speed == 3.0f);
    }
}

TEST_SUITE("editor::writeComponent")
{
    TEST_CASE("writes the values, prepares the component and marks a static entity's Transform static-dirty")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        registry.remove<aegis::StaticDirtyTag>(entity); // A new entity is marked
        const auto& type = *types.find<aegis::Transform>();
        auto& transform = registry.get<aegis::Transform>(entity);

        bool dirtyWhenPrepared = true;
        const auto prepare = [&](const TypeInfo&, void*) { dirtyWhenPrepared = registry.has<aegis::StaticDirtyTag>(entity); };
        const aegis::editor::FieldValues values{ { .field = "location", .value = aegis::reflect::Value{ math::Float3{ 1.0f, 2.0f, 3.0f } } },
            { .field = "scale", .value = aegis::reflect::Value{ math::Float3{ 2.0f } } } };
        REQUIRE(writeComponent(type, registry, entity, &transform, values, prepare).has_value());
        CHECK(transform.location.y == 2.0f);
        CHECK(transform.scale.x == 2.0f);
        CHECK_FALSE(dirtyWhenPrepared);
        CHECK(registry.has<aegis::StaticDirtyTag>(entity));
    }

    TEST_CASE("leaves a dynamic entity's Transform unmarked")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        registry.remove<aegis::StaticDirtyTag>(entity); // A new entity is marked
        registry.add<aegis::DynamicTag>(entity);
        const auto& type = *types.find<aegis::Transform>();
        auto& transform = registry.get<aegis::Transform>(entity);

        const aegis::editor::FieldValues values{ { .field = "location", .value = aegis::reflect::Value{ math::Float3{ 1.0f } } } };
        REQUIRE(writeComponent(type, registry, entity, &transform, values).has_value());
        CHECK(transform.location.x == 1.0f);
        CHECK_FALSE(registry.has<aegis::StaticDirtyTag>(entity));
    }

    TEST_CASE("fails for a field the type does not have, without the change hook")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        registry.remove<aegis::StaticDirtyTag>(entity); // A new entity is marked
        const auto& type = *types.find<aegis::Transform>();
        auto& transform = registry.get<aegis::Transform>(entity);

        const aegis::editor::FieldValues values{ { .field = "height", .value = aegis::reflect::Value{ 1.0f } } };
        const auto written = writeComponent(type, registry, entity, &transform, values);
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error().code == aegis::reflect::ErrorCode::UnknownField);
        CHECK_FALSE(registry.has<aegis::StaticDirtyTag>(entity));
    }
}

TEST_SUITE("editor::sharedComponents")
{
    TEST_CASE("lists the components every entity has, in the first entity's order")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto a = registry.create();
        registry.add<Health>(a);
        registry.add<aegis::PointLight>(a);
        registry.add<aegis::DynamicTag>(a);
        const auto b = registry.create();
        registry.add<aegis::PointLight>(b);
        registry.add<Health>(b);
        const auto c = registry.create();
        registry.add<Health>(c);
        registry.add<aegis::PointLight>(c);
        registry.add<aegis::SpotLight>(c);

        const std::array entities{ a, b, c };
        CHECK(names(sharedComponents(types, registry, entities)) == std::vector<std::string>{ "Transform", "PointLight", "Health" });
        CHECK(names(sharedComponents(types, registry, std::span{ &c, 1 })) == sectionNames(types, world, c));
        CHECK(sharedComponents(types, registry, {}).empty());
    }
}

TEST_SUITE("editor::inactiveFields")
{
    TEST_CASE("names the fields inactive on any of the objects, in registration order")
    {
        TypeRegistry types;
        registerGame(types);
        const auto& type = *types.find<aegis::PostProcess>();
        const aegis::PostProcess manual{ .exposureMode = aegis::ExposureMode::Manual };
        const aegis::PostProcess automatic{ .exposureMode = aegis::ExposureMode::Auto };
        const auto autoFields = std::vector<std::string>{ "exposureCompensation", "minExposure", "maxExposure", "adaptationSpeedUp", "adaptationSpeedDown" };

        const std::array<const void*, 2> manuals{ &manual, &manual };
        CHECK(inactiveFields(type, manuals) == autoFields);
        const std::array<const void*, 1> single{ &automatic };
        CHECK(inactiveFields(type, single) == std::vector<std::string>{ "exposure" });

        // Each mode's fields are active on one of them only: neither is drawn, the fields without a condition are
        std::vector<std::string> both{ "exposure" };
        both.append_range(autoFields);
        const std::array<const void*, 2> mixed{ &manual, &automatic };
        CHECK(inactiveFields(type, mixed) == both);
    }

    TEST_CASE("none for a type without conditions")
    {
        TypeRegistry types;
        registerGame(types);
        const aegis::PointLight light;
        const std::array<const void*, 1> objects{ &light };
        CHECK(inactiveFields(*types.find<aegis::PointLight>(), objects).empty());
    }
}

TEST_SUITE("editor::mixedFields")
{
    TEST_CASE("marks the fields that differ, per element for a vector")
    {
        TypeRegistry types;
        registerGame(types);
        const auto& type = *types.find<aegis::PointLight>();
        aegis::PointLight a;
        aegis::PointLight b;
        aegis::PointLight c;
        b.intensity = 50.0f;            // Differs
        c.color = { 1.0f, 0.5f, 1.0f }; // Only its y differs
        // range is equal on all

        const std::array<const void*, 3> objects{ &a, &b, &c };
        const auto mixed = mixedFields(type, objects);
        REQUIRE(mixed.size() == 2);
        CHECK(mixed[0].field == "color");
        CHECK(mixed[0].elements == aegis::editor::VectorElements::Y);
        CHECK(mixed[1].field == "intensity");
        CHECK(mixed[1].elements == aegis::editor::VectorElements::X);
    }

    TEST_CASE("none for equal values or a single object")
    {
        TypeRegistry types;
        registerGame(types);
        const auto& type = *types.find<aegis::PointLight>();
        aegis::PointLight a;
        aegis::PointLight b;
        b.intensity = 50.0f;

        const std::array<const void*, 2> same{ &a, &a };
        CHECK(mixedFields(type, same).empty());
        const std::array<const void*, 1> single{ &b };
        CHECK(mixedFields(type, single).empty());
    }
}

TEST_SUITE("editor::addableComponents")
{
    TEST_CASE("offers for several entities what some of them lacks, and no singleton")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto a = registry.create();
        registry.add<Health>(a);
        const auto b = registry.create();
        registry.add<Health>(b);
        registry.add<aegis::PointLight>(b);

        const std::array entities{ a, b };
        const auto offered = names(addableComponents(types, registry, entities));
        CHECK_FALSE(contains(offered, "Health")); // Both have it
        CHECK(contains(offered, "PointLight"));   // a lacks it
        CHECK_FALSE(contains(offered, "Sky"));    // A singleton cannot go on several
        CHECK(contains(names(addableComponents(types, registry, std::span{ &a, 1 })), "Sky"));
    }
}

TEST_SUITE("editor::editField of several entities")
{
    TEST_CASE("an edit on three entities is one undo entry that undoes all three")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        std::vector<aegis::world::Entity> entities;
        for (const float intensity : { 10.0f, 20.0f, 30.0f })
        {
            const auto entity = registry.create();
            registry.add<aegis::PointLight>(entity).intensity = intensity;
            entities.push_back(entity);
        }
        const EditWorld edits{ types, registry };
        UndoStack history;
        const auto& type = *types.find<aegis::PointLight>();

        // A drag over two frames, then the release
        REQUIRE(editField(edits, history, entities, type, std::nullopt, "intensity", aegis::reflect::Value{ 40.0f }, VectorElements::All, true).has_value());
        REQUIRE(editField(edits, history, entities, type, std::nullopt, "intensity", aegis::reflect::Value{ 50.0f }, VectorElements::All, true).has_value());
        history.seal();
        for (const auto entity : entities)
            CHECK(registry.get<aegis::PointLight>(entity).intensity == 50.0f);
        CHECK(history.nextUndoTitle() == "Edit PointLight.intensity on 3 entities");

        CHECK(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(registry.get<aegis::PointLight>(entities[0]).intensity == 10.0f);
        CHECK(registry.get<aegis::PointLight>(entities[1]).intensity == 20.0f);
        CHECK(registry.get<aegis::PointLight>(entities[2]).intensity == 30.0f);
        CHECK_FALSE(history.canUndo());
    }

    TEST_CASE("writes only the elements of a vector the edit names")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto a = registry.create();
        registry.get<aegis::Transform>(a).location = { 1.0f, 2.0f, 3.0f };
        const auto b = registry.create();
        registry.get<aegis::Transform>(b).location = { 1.0f, 4.0f, 0.0f };
        UndoStack history;
        const std::array entities{ a, b };

        // x of the active entity's location changed: y and z are each entity's own
        REQUIRE(editField(EditWorld{ types, registry }, history, entities, *types.find<aegis::Transform>(), std::nullopt, "location", aegis::reflect::Value{ math::Float3{ 5.0f, 2.0f, 3.0f } }, VectorElements::X).has_value());
        CHECK(registry.get<aegis::Transform>(a).location == math::Float3{ 5.0f, 2.0f, 3.0f });
        CHECK(registry.get<aegis::Transform>(b).location == math::Float3{ 5.0f, 4.0f, 0.0f });
    }

    TEST_CASE("writes the edited element to every entity, also when the first one already has its value")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto a = registry.create();
        registry.get<aegis::Transform>(a).location = { 0.0f, 2.0f, 3.0f };
        const auto b = registry.create();
        registry.get<aegis::Transform>(b).location = { 5.0f, 4.0f, 0.0f };
        const EditWorld edits{ types, registry };
        UndoStack history;
        const std::array entities{ a, b };

        // x was set to 0 (the axis strip's reset), the value the first entity has
        REQUIRE(editField(edits, history, entities, *types.find<aegis::Transform>(), std::nullopt, "location", aegis::reflect::Value{ math::Float3{ 0.0f, 2.0f, 3.0f } }, VectorElements::X).has_value());
        CHECK(registry.get<aegis::Transform>(a).location == math::Float3{ 0.0f, 2.0f, 3.0f });
        CHECK(registry.get<aegis::Transform>(b).location == math::Float3{ 0.0f, 4.0f, 0.0f });
        CHECK(history.nextUndoTitle() == "Edit Transform.location on 2 entities");

        CHECK(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(registry.get<aegis::Transform>(b).location == math::Float3{ 5.0f, 4.0f, 0.0f });
        CHECK_FALSE(history.canUndo());
    }

    TEST_CASE("writes a color whole")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto a = registry.create();
        registry.add<aegis::PointLight>(a).color = { 1.0f, 0.2f, 1.0f };
        const auto b = registry.create();
        registry.add<aegis::PointLight>(b).color = { 1.0f, 0.4f, 0.0f };
        UndoStack history;
        const std::array entities{ a, b };

        // A pick that keeps the active entity's y and z still gives every entity the picked color
        REQUIRE(editField(EditWorld{ types, registry }, history, entities, *types.find<aegis::PointLight>(), std::nullopt, "color", aegis::reflect::Value{ math::Float3{ 0.5f, 0.2f, 1.0f } }, VectorElements::X).has_value());
        CHECK(registry.get<aegis::PointLight>(b).color == math::Float3{ 0.5f, 0.2f, 1.0f });
    }

    TEST_CASE("reset, paste, add and remove on several entities are one undo entry each")
    {
        TypeRegistry types;
        registerGame(types);
        World world;
        auto& registry = world.registry();
        const auto a = registry.create();
        registry.add<Health>(a).value = 5.0f;
        const auto b = registry.create();
        const auto c = registry.create();
        registry.add<Health>(c).value = 7.0f;
        const EditWorld edits{ types, registry };
        UndoStack history;
        const auto& health = *types.find<Health>();
        const std::array all{ a, b, c };

        REQUIRE(addComponent(edits, history, all, health).has_value());
        CHECK(registry.has<Health>(b));
        CHECK(registry.get<Health>(a).value == 5.0f); // Kept: it had one
        CHECK(history.nextUndoTitle().empty());       // Only b lacked it: its own entry

        REQUIRE(resetFields(edits, history, all, health).has_value());
        CHECK(history.nextUndoTitle() == "Reset Health on 3 entities");
        CHECK(registry.get<Health>(a).value == 100.0f);
        CHECK(registry.get<Health>(c).value == 100.0f);

        const Health copied{ .value = 3.0f };
        const auto text = componentToText(health, &copied);
        REQUIRE(text.has_value());
        REQUIRE(pasteFields(edits, history, all, health, std::nullopt, *text).has_value());
        CHECK(history.nextUndoTitle() == "Paste Health on 3 entities");
        CHECK(registry.get<Health>(b).value == 3.0f);

        REQUIRE(removeComponent(edits, history, all, health).has_value());
        CHECK(history.nextUndoTitle() == "Remove Health from 3 entities");
        CHECK_FALSE(registry.has<Health>(a));

        CHECK(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(registry.get<Health>(c).value == 3.0f);
        CHECK(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(registry.get<Health>(a).value == 5.0f);
        CHECK(registry.get<Health>(c).value == 7.0f);
    }
}
