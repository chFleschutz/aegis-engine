#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace
{
using aegis::Name;
using aegis::StableId;
using aegis::editor::applyEdits;
using aegis::editor::canUnpackSelected;
using aegis::editor::copySelected;
using aegis::editor::cutSelected;
using aegis::editor::destroySelected;
using aegis::editor::duplicateSelected;
using aegis::editor::EditorContext;
using aegis::editor::EditSide;
using aegis::editor::ErrorCode;
using aegis::editor::holdsSubtrees;
using aegis::editor::pasteText;
using aegis::editor::unpackSelected;
using aegis::reflect::TypeRegistry;
using aegis::serialize::InstanceMember;
using aegis::serialize::SceneInstance;
using aegis::world::Entity;
using aegis::world::Registry;
using aegis::world::World;

// A device-less world shown by an EditorContext, with the built-in types and no asset hooks.
struct Fixture
{
    Fixture()
    {
        REQUIRE(aegis::world::registerComponents(types).has_value());
        REQUIRE(aegis::serialize::registerComponents(types).has_value());
        context.setTypes(types);
        context.setWorld(world);
    }

    auto registry() -> Registry& { return world.registry(); }
    auto idOf(Entity entity) -> StableId { return registry().get<StableId>(entity); }

    // Selects 'entities' in their order: the last is the active one.
    auto select(std::initializer_list<Entity> entities) -> void
    {
        std::vector<StableId> ids;
        for (const auto entity : entities)
            ids.push_back(idOf(entity));
        context.selection().assign(ids);
    }

    // The names of the selected entities, in the order they were selected.
    auto selectedNames() -> std::vector<std::string>
    {
        std::vector<std::string> names;
        for (const auto id : context.selection().ids())
            names.push_back(registry().get<Name>(registry().find(id)).name);
        return names;
    }

    // The names of the entity's children, in sibling order.
    auto childNames(Entity parent) -> std::vector<std::string>
    {
        std::vector<std::string> names;
        for (const auto child : registry().children(parent))
            names.push_back(registry().get<Name>(child).name);
        return names;
    }

    auto undoTitle() -> std::string
    {
        auto& history = context.undoStack();
        return aegis::editor::entryTitle(history.nextUndo(), history.nextUndoTitle(), registry());
    }

    auto undo() -> bool
    {
        const auto entry = context.undoStack().undo();
        return !entry.empty() && applyEdits(context.edits(), entry, EditSide::Old).empty();
    }

    // An entity of a scene instance whose holder is gone: nothing of it may be changed.
    auto instanceMember(const std::string& name) -> Entity
    {
        const auto member = registry().create(name);
        registry().add<InstanceMember>(member);
        return member;
    }

    TypeRegistry types;
    World world;
    EditorContext context;
};
}

TEST_SUITE("editor::duplicateSelected")
{
    TEST_CASE("selects the copies, as one undo entry")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto lamp = registry.create("Lamp");
        REQUIRE(registry.addChild(lamp, registry.create("Bulb")).has_value());
        const auto helmet = registry.create("Helmet");
        f.select({ lamp, helmet });

        REQUIRE(duplicateSelected(f.context).has_value());
        CHECK(registry.entityCount() == 6);
        CHECK(f.selectedNames() == std::vector<std::string>{ "Lamp", "Helmet" });
        CHECK_FALSE(f.context.isSelected(lamp));
        CHECK_FALSE(f.context.isSelected(helmet));
        CHECK(f.undoTitle() == "Duplicate 2 entities");

        CHECK(f.undo());
        CHECK(registry.entityCount() == 3);
        CHECK_FALSE(f.context.undoStack().canUndo());
    }

    TEST_CASE("returns the failure of a selected instance member and keeps the selection")
    {
        Fixture f;
        const auto member = f.instanceMember("Member");
        f.select({ member });

        const auto duplicated = duplicateSelected(f.context);
        REQUIRE_FALSE(duplicated.has_value());
        CHECK(duplicated.error().code == ErrorCode::NotEditable);
        CHECK(f.registry().entityCount() == 1);
        CHECK(f.context.isSelected(member));
        CHECK_FALSE(f.context.undoStack().canUndo());
    }
}

TEST_SUITE("editor::pasteText")
{
    TEST_CASE("lands after the active entity among its siblings and selects the copies")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto group = registry.create("Group");
        const auto first = registry.create("First");
        const auto second = registry.create("Second");
        const auto third = registry.create("Third");
        for (const auto child : { first, second, third })
            REQUIRE(registry.addChild(group, child).has_value());
        const auto lamp = registry.create("Lamp");
        const auto helmet = registry.create("Helmet");
        f.select({ lamp, helmet });
        const auto text = copySelected(f.context);
        REQUIRE(text.has_value());
        CHECK(holdsSubtrees(f.types, *text));

        f.select({ third, first }); // The active one is the last selected
        REQUIRE(pasteText(f.context, *text).has_value());
        CHECK(f.childNames(group) == std::vector<std::string>{ "First", "Lamp", "Helmet", "Second", "Third" });
        CHECK(f.selectedNames() == std::vector<std::string>{ "Lamp", "Helmet" });
        CHECK_FALSE(f.context.isSelected(lamp)); // The copies, not the originals
        CHECK(f.undoTitle() == "Paste 2 entities");

        CHECK(f.undo());
        CHECK(f.childNames(group) == std::vector<std::string>{ "First", "Second", "Third" });
        CHECK_FALSE(f.context.undoStack().canUndo());
    }

    TEST_CASE("pastes root entities without an active entity")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto lamp = registry.create("Lamp");
        f.select({ lamp });
        const auto text = copySelected(f.context);
        REQUIRE(text.has_value());

        f.context.selection().clear();
        REQUIRE(pasteText(f.context, *text).has_value());
        CHECK(registry.entityCount() == 2);
        REQUIRE(f.context.selectedEntity());
        CHECK_FALSE(registry.parent(f.context.selectedEntity()));
        CHECK(f.context.selectedEntity() != lamp);
    }

    TEST_CASE("is refused beside an instance member, which the error names")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto lamp = registry.create("Lamp");
        f.select({ lamp });
        const auto text = copySelected(f.context);
        REQUIRE(text.has_value());

        const auto member = f.instanceMember("Member");
        f.select({ member });
        const auto pasted = pasteText(f.context, *text);
        REQUIRE_FALSE(pasted.has_value());
        CHECK(pasted.error().code == ErrorCode::NotEditable);
        CHECK(pasted.error().message.contains("'Member'"));
        CHECK(registry.entityCount() == 2);
        CHECK(f.context.isSelected(member));
        CHECK_FALSE(f.context.undoStack().canUndo());
    }

    TEST_CASE("a text without subtrees changes nothing")
    {
        Fixture f;
        const auto lamp = f.registry().create("Lamp");
        f.select({ lamp });

        CHECK_FALSE(holdsSubtrees(f.types, "Lamp"));
        CHECK(pasteText(f.context, "Lamp").has_value());
        CHECK(pasteText(f.context, "").has_value());
        CHECK(f.registry().entityCount() == 1);
        CHECK(f.context.isSelected(lamp));
        CHECK_FALSE(f.context.undoStack().canUndo());
    }
}

TEST_SUITE("editor::cutSelected")
{
    TEST_CASE("is one undo entry that restores every cut entity")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto lamp = registry.create("Lamp");
        REQUIRE(registry.addChild(lamp, registry.create("Bulb")).has_value());
        const auto helmet = registry.create("Helmet");
        const auto lampId = f.idOf(lamp);
        const auto helmetId = f.idOf(helmet);
        f.select({ lamp, helmet });

        const auto text = cutSelected(f.context);
        REQUIRE(text.has_value());
        CHECK(holdsSubtrees(f.types, *text));
        CHECK(registry.entityCount() == 0);
        CHECK(f.context.selection().empty());
        CHECK(f.undoTitle() == "Cut 2 entities");

        CHECK(f.undo());
        CHECK(registry.entityCount() == 3);
        CHECK(registry.find(lampId));
        CHECK(registry.find(helmetId));
        CHECK_FALSE(f.context.undoStack().canUndo());

        // The text pastes the entities back
        f.context.selection().clear();
        REQUIRE(pasteText(f.context, *text).has_value());
        CHECK(registry.entityCount() == 6);
    }

    TEST_CASE("one entity titles the entry with its name")
    {
        Fixture f;
        const auto lamp = f.registry().create("Lamp");
        f.select({ lamp });
        REQUIRE(cutSelected(f.context).has_value());
        CHECK(f.undoTitle() == "Cut 'Lamp'");
    }

    TEST_CASE("returns the failed copy of an instance member and destroys nothing")
    {
        Fixture f;
        const auto lamp = f.registry().create("Lamp");
        const auto member = f.instanceMember("Member");
        f.select({ lamp, member });

        const auto text = cutSelected(f.context);
        REQUIRE_FALSE(text.has_value());
        CHECK(text.error().code == ErrorCode::NotEditable);
        CHECK(f.registry().entityCount() == 2);
        CHECK(f.context.isSelected(lamp));
        CHECK_FALSE(f.context.undoStack().canUndo());
    }
}

TEST_SUITE("editor::destroySelected")
{
    TEST_CASE("of a plain root and an instance member destroys the first, clears the selection and returns the failure")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto lamp = registry.create("Lamp");
        REQUIRE(registry.addChild(lamp, registry.create("Bulb")).has_value());
        const auto member = f.instanceMember("Member");
        const auto lampId = f.idOf(lamp);
        f.select({ lamp, member });

        const auto destroyed = destroySelected(f.context);
        REQUIRE_FALSE(destroyed.has_value());
        CHECK(destroyed.error().code == ErrorCode::NotEditable);
        CHECK_FALSE(registry.find(lampId));
        CHECK(registry.valid(member));
        CHECK(registry.entityCount() == 1);
        CHECK(f.context.selection().empty());

        // One undo entry
        CHECK(f.undo());
        CHECK(registry.find(lampId));
        CHECK(registry.entityCount() == 3);
        CHECK_FALSE(f.context.undoStack().canUndo());
    }

    TEST_CASE("a selected child goes with its selected parent")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto lamp = registry.create("Lamp");
        const auto bulb = registry.create("Bulb");
        REQUIRE(registry.addChild(lamp, bulb).has_value());
        f.select({ bulb, lamp });

        REQUIRE(destroySelected(f.context).has_value());
        CHECK(registry.entityCount() == 0);
        CHECK(f.context.selection().empty());
        CHECK(f.undoTitle() == "Delete 'Lamp'");
    }
}

TEST_SUITE("editor::unpackSelected")
{
    TEST_CASE("skips a root without an instance")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto plain = registry.create("Plain");
        const auto holder = registry.create("Holder");
        registry.add<SceneInstance>(holder);
        f.select({ plain, holder });
        CHECK(canUnpackSelected(f.context));

        REQUIRE(unpackSelected(f.context).has_value());
        CHECK_FALSE(registry.has<SceneInstance>(holder));
        CHECK(registry.valid(plain));
        CHECK(f.context.isSelected(plain));
        CHECK(f.context.isSelected(holder));
        CHECK(f.undoTitle() == "Unpack 'Holder'");

        CHECK(f.undo());
        CHECK(registry.has<SceneInstance>(holder));
        CHECK_FALSE(f.context.undoStack().canUndo());
    }

    TEST_CASE("two holders are one undo entry")
    {
        Fixture f;
        auto& registry = f.registry();
        const auto first = registry.create("First");
        const auto second = registry.create("Second");
        registry.add<SceneInstance>(first);
        registry.add<SceneInstance>(second);
        f.select({ first, second });

        REQUIRE(unpackSelected(f.context).has_value());
        CHECK(f.undoTitle() == "Unpack 2 instances");
        CHECK(f.undo());
        CHECK(registry.has<SceneInstance>(first));
        CHECK(registry.has<SceneInstance>(second));
        CHECK_FALSE(f.context.undoStack().canUndo());
    }

    TEST_CASE("does nothing when no selected root holds an instance")
    {
        Fixture f;
        const auto plain = f.registry().create("Plain");
        f.select({ plain });
        CHECK_FALSE(canUnpackSelected(f.context));
        CHECK(unpackSelected(f.context).has_value());
        CHECK_FALSE(f.context.undoStack().canUndo());
    }
}

TEST_SUITE("editor selection edits")
{
    TEST_CASE("nothing happens without a selection")
    {
        Fixture f;
        auto& registry = f.registry();
        registry.create("Lamp");

        CHECK(duplicateSelected(f.context).has_value());
        CHECK(destroySelected(f.context).has_value());
        CHECK(unpackSelected(f.context).has_value());
        CHECK_FALSE(canUnpackSelected(f.context));
        const auto copied = copySelected(f.context);
        REQUIRE(copied.has_value());
        CHECK(copied->empty());
        const auto cut = cutSelected(f.context);
        REQUIRE(cut.has_value());
        CHECK(cut->empty());

        CHECK(registry.entityCount() == 1);
        CHECK(f.context.selection().empty());
        CHECK_FALSE(f.context.undoStack().canUndo());
    }

    TEST_CASE("nothing happens without a world")
    {
        EditorContext context;
        CHECK(duplicateSelected(context).has_value());
        CHECK(destroySelected(context).has_value());
        CHECK(unpackSelected(context).has_value());
        CHECK(pasteText(context, "Lamp").has_value());
        CHECK_FALSE(canUnpackSelected(context));
        const auto copied = copySelected(context);
        REQUIRE(copied.has_value());
        CHECK(copied->empty());
        const auto cut = cutSelected(context);
        REQUIRE(cut.has_value());
        CHECK(cut->empty());
        CHECK_FALSE(context.undoStack().canUndo());
    }
}
