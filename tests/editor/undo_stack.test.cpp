#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.reflect;
import aegis.rhi.types;
import aegis.ui;
import aegis.world;

namespace
{
using aegis::StableId;
using aegis::editor::AddComponentEdit;
using aegis::editor::applyEdit;
using aegis::editor::applyEdits;
using aegis::editor::ComponentEdit;
using aegis::editor::Edit;
using aegis::editor::EditSide;
using aegis::editor::EditWorld;
using aegis::editor::entryTitle;
using aegis::editor::FieldEdit;
using aegis::editor::UndoGroup;
using aegis::editor::UndoStack;
using aegis::reflect::TypeRegistry;
using aegis::reflect::Value;
using aegis::world::World;

// A game's own component, registered like the built-in ones: undo needs no editor code for it.
struct Health
{
    float value{ 100.0f };
    int armor{ 0 };
};

constexpr StableId entityA{ 1 };
constexpr StableId entityB{ 2 };

auto edit(StableId entity, std::string field, float from, float to) -> FieldEdit
{
    return { .entity = entity, .type = "Health", .field = std::move(field), .oldValue = Value{ from }, .newValue = Value{ to } };
}

// The field edit of an entry of one edit; the stack holds every kind of edit.
auto field(std::span<const Edit> entry) -> const FieldEdit&
{
    REQUIRE(entry.size() == 1);
    const auto* edit = std::get_if<FieldEdit>(&entry.front());
    REQUIRE(edit);
    return *edit;
}

auto registerHealth(TypeRegistry& types) -> void
{
    auto health = aegis::world::registerComponent<Health>(types, "Health");
    REQUIRE(health.has_value());
    health->field("value", &Health::value).field("armor", &Health::armor);
}
}

TEST_SUITE("editor::UndoStack")
{
    TEST_CASE("edits of other files than the scene's leave the world as it was saved")
    {
        UndoStack stack;
        CHECK_FALSE(stack.worldDirty());

        aegis::ui::ThemeStates overrides;
        overrides[aegis::ui::ControlState::Normal].fontSize = 20.0f;
        const std::array<Edit, 9> documentEdits{
            aegis::editor::MaterialEdit{ .material = 1, .parameter = "roughness", .newValue = aegis::reflect::Node::makeNumber(0.5) },
            aegis::editor::MaterialModeEdit{ .material = 1, .newCullMode = aegis::rhi::CullMode::None },
            aegis::editor::SocketEdit{ .skeleton = 1, .newSockets = { { .name = "hand" } } },
            aegis::editor::ImportSettingsEdit{ .asset = 1, .newValue = false },
            aegis::editor::ControlFieldEdit{ .document = 1, .field = "value", .oldValue = Value{ 1.0f }, .newValue = Value{ 2.0f } },
            aegis::editor::ControlRenameEdit{ .document = 1, .oldName = "Score", .newName = "Points" },
            aegis::editor::ControlSubtreeEdit{ .document = 1 },
            aegis::editor::ControlMoveEdit{ .document = 1 },
            aegis::editor::ControlThemeEdit{ .document = 1, .newOverrides = overrides },
        };
        for (const auto& documentEdit : documentEdits)
        {
            stack.record(documentEdit);
            CHECK(stack.dirty());
            CHECK_FALSE(stack.worldDirty());
            stack.markSaved();
        }
        stack.record(documentEdits[0]);
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        CHECK(stack.worldDirty());

        SUBCASE("undone, the world is the saved one again")
        {
            (void)stack.undo();
            CHECK(stack.dirty());
            CHECK_FALSE(stack.worldDirty());
        }
        SUBCASE("undone from the saved state, it is not")
        {
            stack.markSaved();
            CHECK_FALSE(stack.worldDirty());
            (void)stack.undo();
            CHECK(stack.worldDirty());
        }
        SUBCASE("a group with one edit of the world changes it")
        {
            stack.markSaved();
            {
                const UndoGroup group{ stack, "Both" };
                stack.record(documentEdits[1]);
                stack.record(edit(entityA, "value", 2.0f, 3.0f));
            }
            CHECK(stack.worldDirty());
        }
        SUBCASE("a document edit that replaces an undone one of a document keeps it saved")
        {
            stack.markSaved();
            stack.record(documentEdits[0]);
            stack.markSaved();
            (void)stack.undo();
            stack.record(documentEdits[1]);
            CHECK(stack.dirty());
            CHECK_FALSE(stack.worldDirty());
            (void)stack.undo();
            (void)stack.undo(); // The edit of the world, which the save has
            CHECK(stack.worldDirty());
        }
        SUBCASE("a document edit that replaces an undone one of the world does not")
        {
            stack.markSaved();
            (void)stack.undo();
            stack.record(documentEdits[1]);
            CHECK(stack.worldDirty());
        }
        SUBCASE("entries dropped after a failed undo or redo count as undone or kept")
        {
            stack.markSaved();
            stack.record(documentEdits[0]);
            SUBCASE("documents' only")
            {
                stack.dropUndoSide();
                CHECK(stack.dirty());
                CHECK_FALSE(stack.worldDirty());
                stack.record(documentEdits[0]);
                stack.markSaved();
                (void)stack.undo();
                stack.dropRedoSide();
                CHECK(stack.dirty());
                CHECK_FALSE(stack.worldDirty());
            }
            SUBCASE("the world's too")
            {
                stack.record(edit(entityA, "value", 2.0f, 3.0f));
                stack.dropUndoSide();
                CHECK(stack.worldDirty());
            }
        }
        SUBCASE("past maxDepth, only an edit of the world makes it unsaved")
        {
            stack.markSaved();
            const auto fill = [&stack, &documentEdits] {
                for (std::size_t i = 0; i < UndoStack::maxDepth; ++i)
                    stack.record(documentEdits[1]);
            };
            fill();
            fill();
            CHECK(stack.dirty());
            CHECK_FALSE(stack.worldDirty());
            stack.record(edit(entityA, "value", 2.0f, 3.0f));
            fill();
            CHECK(stack.worldDirty());
        }
        SUBCASE("with the saved state out of the history, it is unsaved")
        {
            stack.markUnsaved();
            CHECK(stack.worldDirty());
        }
    }

    TEST_CASE("starts empty and clean")
    {
        UndoStack stack;
        CHECK_FALSE(stack.canUndo());
        CHECK_FALSE(stack.canRedo());
        CHECK_FALSE(stack.dirty());
        CHECK(stack.undo().empty());
        CHECK(stack.redo().empty());
    }

    TEST_CASE("undo and redo walk the recorded edits")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        stack.record(edit(entityA, "value", 2.0f, 3.0f));

        const auto second = stack.undo();
        REQUIRE_FALSE(second.empty());
        CHECK(std::get<float>(field(second).oldValue) == 2.0f);
        const auto first = stack.undo();
        REQUIRE_FALSE(first.empty());
        CHECK(std::get<float>(field(first).oldValue) == 1.0f);
        CHECK_FALSE(stack.canUndo());

        const auto again = stack.redo();
        REQUIRE_FALSE(again.empty());
        CHECK(std::get<float>(field(again).newValue) == 2.0f);
        CHECK(stack.canRedo());
    }

    TEST_CASE("names the edits undo and redo take next without taking them")
    {
        UndoStack stack;
        CHECK(stack.nextUndo().empty());
        CHECK(stack.nextRedo().empty());
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        stack.record(edit(entityA, "armor", 0.0f, 5.0f));

        CHECK(field(stack.nextUndo()).field == "armor");
        CHECK(stack.nextRedo().empty());
        CHECK(stack.canUndo()); // Looking does not step

        (void)stack.undo();
        CHECK(field(stack.nextUndo()).field == "value");
        CHECK(field(stack.nextRedo()).field == "armor");
        (void)stack.undo();
        CHECK(stack.nextUndo().empty());
        CHECK(field(stack.nextRedo()).field == "value");
    }

    TEST_CASE("a new edit drops what was undone")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        stack.record(edit(entityA, "value", 2.0f, 3.0f));
        (void)stack.undo();
        stack.record(edit(entityA, "value", 2.0f, 9.0f));

        CHECK_FALSE(stack.canRedo());
        const auto last = stack.undo();
        REQUIRE_FALSE(last.empty());
        CHECK(std::get<float>(field(last).newValue) == 9.0f);
    }

    TEST_CASE("ignores an edit that changes nothing")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 1.0f));
        CHECK_FALSE(stack.canUndo());
    }

    TEST_CASE("merges a continuous edit of one field into one entry")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f), true);
        stack.record(edit(entityA, "value", 2.0f, 3.0f), true);
        stack.record(edit(entityA, "value", 3.0f, 4.0f), false);

        const auto drag = stack.undo();
        REQUIRE_FALSE(drag.empty());
        CHECK(std::get<float>(field(drag).oldValue) == 1.0f);
        CHECK(std::get<float>(field(drag).newValue) == 4.0f);
        CHECK_FALSE(stack.canUndo());
    }

    TEST_CASE("does not merge after the drag is sealed or into another field or entity")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f), true);
        stack.seal();
        stack.record(edit(entityA, "value", 2.0f, 3.0f), true);
        stack.record(edit(entityA, "armor", 0.0f, 1.0f), true);
        stack.record(edit(entityB, "armor", 0.0f, 1.0f), true);

        int entries = 0;
        while (!stack.undo().empty())
            ++entries;
        CHECK(entries == 4);
    }

    TEST_CASE("tracks the saved state")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        CHECK(stack.dirty());

        stack.markSaved();
        CHECK_FALSE(stack.dirty());

        stack.record(edit(entityA, "value", 2.0f, 3.0f));
        CHECK(stack.dirty());
        (void)stack.undo();
        CHECK_FALSE(stack.dirty());
        (void)stack.undo();
        CHECK(stack.dirty());
        (void)stack.redo();
        CHECK_FALSE(stack.dirty());
    }

    TEST_CASE("stays dirty once the saved state left the history")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        stack.record(edit(entityA, "value", 2.0f, 3.0f));
        stack.markSaved();
        (void)stack.undo();
        (void)stack.undo();
        stack.record(edit(entityA, "value", 1.0f, 5.0f)); // Replaces the saved state's edits

        CHECK(stack.dirty());
        (void)stack.undo();
        CHECK(stack.dirty());
    }

    TEST_CASE("a drag is not extended after saving")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f), true);
        stack.markSaved();
        stack.record(edit(entityA, "value", 2.0f, 3.0f), true);

        CHECK(stack.dirty());
        (void)stack.undo();
        CHECK_FALSE(stack.dirty());
    }

    TEST_CASE("keeps at most maxDepth entries")
    {
        UndoStack stack;
        for (std::size_t i = 0; i < UndoStack::maxDepth + 10; ++i)
            stack.record(edit(entityA, "value", static_cast<float>(i), static_cast<float>(i + 1)));

        std::size_t entries = 0;
        while (!stack.undo().empty())
            ++entries;
        CHECK(entries == UndoStack::maxDepth);
    }

    TEST_CASE("markUnsaved makes the stack dirty until the next save")
    {
        UndoStack stack;
        stack.markUnsaved();
        CHECK(stack.dirty());

        // Undo and redo never reach a saved state: it is not in the history
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        (void)stack.undo();
        CHECK(stack.dirty());
        (void)stack.redo();
        CHECK(stack.dirty());

        stack.markSaved();
        CHECK_FALSE(stack.dirty());
        (void)stack.undo();
        CHECK(stack.dirty());
    }

    TEST_CASE("clear forgets the history and counts as saved")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        stack.clear();
        CHECK_FALSE(stack.canUndo());
        CHECK_FALSE(stack.dirty());
    }
}

TEST_SUITE("editor::UndoGroup")
{
    TEST_CASE("records the edits of a group as one entry, in order")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 0.0f, 1.0f));
        {
            UndoGroup group{ stack, "Edit 2 entities" };
            stack.record(edit(entityA, "value", 1.0f, 2.0f));
            stack.record(edit(entityB, "armor", 0.0f, 5.0f));
        }

        const auto entry = stack.undo();
        REQUIRE(entry.size() == 2);
        CHECK(std::get<FieldEdit>(entry[0]).entity == entityA);
        CHECK(std::get<FieldEdit>(entry[1]).entity == entityB);
        CHECK(field(stack.undo()).entity == entityA); // The edit before the group
        CHECK_FALSE(stack.canUndo());
        CHECK(stack.redo().size() == 1);
        CHECK(stack.redo().size() == 2);
    }

    TEST_CASE("names the group's entry by its title")
    {
        TypeRegistry types;
        registerHealth(types);
        World world;
        auto& registry = world.registry();
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        CHECK(stack.nextUndoTitle().empty());
        CHECK(entryTitle(stack.nextUndo(), stack.nextUndoTitle(), registry) == "Edit Health.value");
        {
            UndoGroup group{ stack, "Delete 2 entities" };
            stack.record(edit(entityA, "value", 2.0f, 3.0f));
            stack.record(edit(entityB, "value", 2.0f, 3.0f));
        }

        CHECK(stack.nextUndoTitle() == "Delete 2 entities");
        CHECK(entryTitle(stack.nextUndo(), stack.nextUndoTitle(), registry) == "Delete 2 entities");
        (void)stack.undo();
        CHECK(stack.nextRedoTitle() == "Delete 2 entities");
        CHECK(stack.nextUndoTitle().empty());
        CHECK(entryTitle({}, {}, registry).empty());
    }

    TEST_CASE("an empty group adds no entry")
    {
        UndoStack stack;
        {
            UndoGroup group{ stack, "Nothing" };
        }
        {
            UndoGroup group{ stack, "No change" };
            stack.record(edit(entityA, "value", 1.0f, 1.0f));
        }
        CHECK_FALSE(stack.canUndo());
        CHECK_FALSE(stack.dirty());
    }

    TEST_CASE("a group opened inside a group joins it")
    {
        UndoStack stack;
        {
            UndoGroup outer{ stack, "Outer" };
            stack.record(edit(entityA, "value", 1.0f, 2.0f));
            {
                UndoGroup inner{ stack, "Inner" };
                stack.record(edit(entityB, "value", 1.0f, 2.0f));
            }
            stack.record(edit(entityA, "armor", 0.0f, 1.0f));
        }

        CHECK(stack.nextUndoTitle() == "Outer");
        CHECK(stack.undo().size() == 3);
        CHECK_FALSE(stack.canUndo());
    }

    TEST_CASE("merges a continuous edit inside the group, also between edits of other targets")
    {
        UndoStack stack;
        {
            UndoGroup group{ stack, "Move 2 entities" };
            stack.record(edit(entityA, "value", 1.0f, 2.0f), true);
            stack.record(edit(entityB, "value", 1.0f, 2.0f), true);
            stack.record(edit(entityA, "value", 2.0f, 3.0f), true);
            stack.record(edit(entityB, "value", 2.0f, 3.0f), false);
        }

        const auto entry = stack.undo();
        REQUIRE(entry.size() == 2);
        CHECK(std::get<float>(std::get<FieldEdit>(entry[0]).oldValue) == 1.0f);
        CHECK(std::get<float>(std::get<FieldEdit>(entry[0]).newValue) == 3.0f);
        CHECK(std::get<float>(std::get<FieldEdit>(entry[1]).oldValue) == 1.0f);
        CHECK(std::get<float>(std::get<FieldEdit>(entry[1]).newValue) == 3.0f);
    }

    TEST_CASE("a continuous edit does not merge across the group's bounds")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f), true);
        {
            UndoGroup group{ stack, "Group" };
            stack.record(edit(entityA, "value", 2.0f, 3.0f), true);
        }
        stack.record(edit(entityA, "value", 3.0f, 4.0f), true);

        CHECK(std::get<float>(field(stack.undo()).oldValue) == 3.0f);
        CHECK(std::get<float>(field(stack.undo()).oldValue) == 2.0f);
        CHECK(std::get<float>(field(stack.undo()).oldValue) == 1.0f);
    }

    TEST_CASE("continuous groups of one title extend one entry until sealed")
    {
        UndoStack stack;
        // Two frames of a drag of one field on two entities, then the release
        for (const auto [from, to] : { std::pair{ 1.0f, 2.0f }, std::pair{ 2.0f, 3.0f } })
        {
            UndoGroup group{ stack, "Edit Health.value on 2 entities", true };
            stack.record(edit(entityA, "value", from, to), true);
            stack.record(edit(entityB, "value", from, to), true);
        }
        stack.seal();
        {
            UndoGroup group{ stack, "Edit Health.value on 2 entities", true };
            stack.record(edit(entityA, "value", 3.0f, 4.0f), true);
        }

        CHECK(stack.undo().size() == 1); // The second drag
        const auto entry = stack.undo();
        REQUIRE(entry.size() == 2);
        CHECK(std::get<float>(std::get<FieldEdit>(entry[0]).oldValue) == 1.0f);
        CHECK(std::get<float>(std::get<FieldEdit>(entry[0]).newValue) == 3.0f);
        CHECK(std::get<float>(std::get<FieldEdit>(entry[1]).oldValue) == 1.0f);
        CHECK(std::get<float>(std::get<FieldEdit>(entry[1]).newValue) == 3.0f);
        CHECK_FALSE(stack.canUndo());
    }

    TEST_CASE("a continuous group does not extend another title's entry, an edit outside it or a plain group")
    {
        UndoStack stack;
        {
            UndoGroup group{ stack, "Edit Health.value on 2 entities", true };
            stack.record(edit(entityA, "value", 1.0f, 2.0f), true);
        }
        {
            UndoGroup group{ stack, "Edit Health.armor on 2 entities", true };
            stack.record(edit(entityA, "armor", 0.0f, 1.0f), true);
        }
        stack.record(edit(entityB, "value", 1.0f, 2.0f), true);
        {
            UndoGroup group{ stack, "Edit Health.armor on 2 entities", true };
            stack.record(edit(entityA, "armor", 1.0f, 2.0f), true);
        }
        {
            UndoGroup group{ stack, "Edit Health.armor on 2 entities" };
            stack.record(edit(entityA, "armor", 2.0f, 3.0f));
        }
        {
            UndoGroup group{ stack, "Edit Health.armor on 2 entities", true };
            stack.record(edit(entityA, "armor", 3.0f, 4.0f), true);
        }

        for (const float from : { 3.0f, 2.0f, 1.0f })
            CHECK(std::get<float>(field(stack.undo()).oldValue) == from);
        CHECK(field(stack.undo()).entity == entityB);
        CHECK(std::get<float>(field(stack.undo()).oldValue) == 0.0f);
        CHECK(std::get<float>(field(stack.undo()).oldValue) == 1.0f);
        CHECK_FALSE(stack.canUndo());
    }

    TEST_CASE("the saved state counts a group as one step")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        stack.markSaved();
        {
            UndoGroup group{ stack, "Group" };
            stack.record(edit(entityA, "value", 2.0f, 3.0f));
            stack.record(edit(entityB, "value", 2.0f, 3.0f));
        }

        CHECK(stack.dirty());
        (void)stack.undo();
        CHECK_FALSE(stack.dirty());
        (void)stack.redo();
        CHECK(stack.dirty());
    }

    TEST_CASE("a group after an undo drops what was undone")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        (void)stack.undo();
        {
            UndoGroup group{ stack, "Group" };
            stack.record(edit(entityB, "value", 1.0f, 2.0f));
            stack.record(edit(entityB, "armor", 0.0f, 1.0f));
        }

        CHECK_FALSE(stack.canRedo());
        CHECK(stack.undo().size() == 2);
        CHECK_FALSE(stack.canUndo());
    }
}

TEST_SUITE("editor::applyEdits")
{
    TEST_CASE("undoes a group's edits last to first and redoes them first to last")
    {
        TypeRegistry types;
        registerHealth(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        const auto id = registry.get<StableId>(entity);
        registry.add<Health>(entity).value = 3.0f; // The edits, already applied

        UndoStack stack;
        {
            UndoGroup group{ stack, "Two steps" };
            stack.record(edit(id, "value", 1.0f, 2.0f));
            stack.record(edit(id, "value", 2.0f, 3.0f));
        }

        CHECK(applyEdits(EditWorld{ types, registry }, stack.undo(), EditSide::Old).empty());
        CHECK(registry.get<Health>(entity).value == 1.0f); // Forwards would leave 2
        CHECK(applyEdits(EditWorld{ types, registry }, stack.redo(), EditSide::New).empty());
        CHECK(registry.get<Health>(entity).value == 3.0f); // Backwards would leave 2
    }

    TEST_CASE("rolls back the edits that applied when one no longer applies")
    {
        TypeRegistry types;
        registerHealth(types);
        World world;
        auto& registry = world.registry();
        const auto a = registry.create();
        const auto b = registry.create();
        const auto idA = registry.get<StableId>(a);
        const auto idB = registry.get<StableId>(b);
        registry.add<Health>(a).value = 2.0f; // The edits, already applied
        registry.add<Health>(b).value = 2.0f;

        UndoStack stack;
        {
            UndoGroup group{ stack, "Two entities" };
            stack.record(edit(idA, "value", 1.0f, 2.0f));
            stack.record(edit(idB, "value", 1.0f, 2.0f));
        }
        registry.destroyKeepingChildren(a); // Outside the history: the Old side writes b, then fails on a

        const auto failures = applyEdits(EditWorld{ types, registry }, stack.nextUndo(), EditSide::Old);
        CHECK(failures.size() == 1);
        CHECK(registry.get<Health>(b).value == 2.0f);
    }

    TEST_CASE("rolls back the fields a failing component edit wrote")
    {
        TypeRegistry types;
        registerHealth(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        const auto id = registry.get<StableId>(entity);
        registry.add<Health>(entity).value = 2.0f;

        // Its old side writes 'value', then fails on a field Health does not have
        const std::vector<Edit> edits{ ComponentEdit{
            .entity = id,
            .type = "Health",
            .oldValues = { { "value", Value{ 1.0f } }, { "missing", Value{ 0.0f } } },
            .newValues = { { "value", Value{ 2.0f } } },
        } };
        const auto failures = applyEdits(EditWorld{ types, registry }, edits, EditSide::Old);
        CHECK(failures.size() == 1);
        CHECK(registry.get<Health>(entity).value == 2.0f);
    }

    TEST_CASE("does not reverse a failing edit that changed nothing")
    {
        TypeRegistry types;
        registerHealth(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        const auto id = registry.get<StableId>(entity);
        registry.add<Health>(entity).value = 5.0f; // Added outside the history, after the edit was undone

        // Its new side adds Health, which the entity already has: its old side would remove that one
        const std::vector<Edit> edits{ AddComponentEdit{ .entity = id, .type = "Health" } };
        const auto failures = applyEdits(EditWorld{ types, registry }, edits, EditSide::New);
        CHECK(failures.size() == 1);
        REQUIRE(registry.has<Health>(entity));
        CHECK(registry.get<Health>(entity).value == 5.0f);
    }

    TEST_CASE("a failed redo leaves the world unchanged")
    {
        TypeRegistry types;
        registerHealth(types);
        World world;
        auto& registry = world.registry();
        const auto a = registry.create();
        const auto b = registry.create();
        const auto idA = registry.get<StableId>(a);
        const auto idB = registry.get<StableId>(b);
        registry.add<Health>(a).value = 1.0f; // The edits, undone
        registry.add<Health>(b).value = 1.0f;

        const std::vector<Edit> edits{ edit(idA, "value", 1.0f, 2.0f), edit(idB, "value", 1.0f, 2.0f) };
        registry.destroyKeepingChildren(b); // The New side writes a, then fails on b

        const auto failures = applyEdits(EditWorld{ types, registry }, edits, EditSide::New);
        CHECK(failures.size() == 1);
        CHECK(registry.get<Health>(a).value == 1.0f);
    }
}

namespace
{
// Three entries of one edit each, the last two undone: the position is 1
auto threeEntriesAtOne() -> UndoStack
{
    UndoStack stack;
    stack.record(edit(entityA, "value", 1.0f, 2.0f));
    stack.record(edit(entityA, "value", 2.0f, 3.0f));
    stack.record(edit(entityA, "value", 3.0f, 4.0f));
    (void)stack.undo();
    (void)stack.undo();
    return stack;
}
}

TEST_SUITE("editor::UndoStack drop")
{
    TEST_CASE("dropUndoSide removes what can be undone and keeps the redo side")
    {
        auto stack = threeEntriesAtOne();
        stack.markSaved();
        stack.dropUndoSide();

        CHECK_FALSE(stack.canUndo());
        CHECK_FALSE(stack.dirty()); // The saved marker was at the position
        CHECK(std::get<float>(field(stack.redo()).newValue) == 3.0f);
        CHECK(std::get<float>(field(stack.redo()).newValue) == 4.0f);
        CHECK_FALSE(stack.canRedo());
    }

    TEST_CASE("dropUndoSide moves a saved marker on the redo side with its entry")
    {
        auto stack = threeEntriesAtOne();
        (void)stack.redo();
        stack.markSaved(); // At 2
        (void)stack.undo();
        stack.dropUndoSide();

        CHECK(stack.dirty());
        (void)stack.redo();
        CHECK_FALSE(stack.dirty());
        (void)stack.redo();
        CHECK(stack.dirty());
    }

    TEST_CASE("dropUndoSide with the saved marker among the dropped entries stays dirty until saved")
    {
        auto stack = threeEntriesAtOne();
        (void)stack.undo();
        stack.markSaved(); // At 0
        (void)stack.redo();
        stack.dropUndoSide();

        CHECK(stack.dirty());
        (void)stack.redo();
        CHECK(stack.dirty());
        stack.markSaved();
        CHECK_FALSE(stack.dirty());
    }

    TEST_CASE("dropRedoSide removes what can be redone and keeps the undo side")
    {
        auto stack = threeEntriesAtOne();
        stack.dropRedoSide();

        CHECK_FALSE(stack.canRedo());
        CHECK(stack.dirty());
        CHECK(std::get<float>(field(stack.undo()).oldValue) == 1.0f);
        CHECK_FALSE(stack.dirty());
        CHECK_FALSE(stack.canUndo());
    }

    TEST_CASE("dropRedoSide with the saved marker among the dropped entries stays dirty until saved")
    {
        auto stack = threeEntriesAtOne();
        (void)stack.redo();
        stack.markSaved(); // At 2
        (void)stack.undo();
        stack.dropRedoSide();

        CHECK(stack.dirty());
        (void)stack.undo();
        CHECK(stack.dirty());
    }

    TEST_CASE("after dropRedoSide a continuous edit opens an entry of its own")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f), true); // Still open: the next entry does not seal it
        stack.record(edit(entityB, "value", 1.0f, 2.0f));
        (void)stack.undo();
        stack.dropRedoSide();

        stack.record(edit(entityA, "value", 2.0f, 3.0f), true);
        CHECK(std::get<float>(field(stack.undo()).oldValue) == 2.0f);
        CHECK(std::get<float>(field(stack.undo()).oldValue) == 1.0f);
    }

    TEST_CASE("after dropRedoSide a continuous group opens an entry of its own")
    {
        UndoStack stack;
        {
            UndoGroup group{ stack, "Drag", true };
            stack.record(edit(entityA, "value", 1.0f, 2.0f), true);
        }
        stack.dropRedoSide(); // Nothing to redo: the drag's entry stays, ended

        {
            UndoGroup group{ stack, "Drag", true };
            stack.record(edit(entityA, "value", 2.0f, 3.0f), true);
        }
        CHECK(std::get<float>(field(stack.undo()).oldValue) == 2.0f);
        CHECK(std::get<float>(field(stack.undo()).oldValue) == 1.0f);
    }
}

namespace
{
auto roughnessEdit(double from, double to) -> Edit
{
    return aegis::editor::MaterialEdit{ .material = 1, .parameter = "roughness", .oldValue = aegis::reflect::Node::makeNumber(from), .newValue = aegis::reflect::Node::makeNumber(to) };
}

// The roughness a material edit alone in its entry writes as it is undone; none for any other entry.
auto oldRoughness(std::span<const Edit> entry) -> std::optional<double>
{
    const auto* material = entry.size() == 1 ? std::get_if<aegis::editor::MaterialEdit>(&entry.front()) : nullptr;
    return material && material->oldValue ? material->oldValue->number() : std::nullopt;
}
}

TEST_SUITE("editor::UndoStack appendDocumentEdits")
{
    TEST_CASE("appends the entries that edit documents, in order, and leaves the world's out")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        UndoStack other;
        other.record(roughnessEdit(0.1, 0.2));
        other.record(edit(entityB, "value", 1.0f, 2.0f));
        other.record(aegis::editor::ImportSettingsEdit{ .asset = 1, .newValue = false });
        other.record(roughnessEdit(0.2, 0.3));

        stack.appendDocumentEdits(std::move(other));
        CHECK_FALSE(stack.canRedo());
        CHECK(oldRoughness(stack.undo()) == 0.2);
        const auto settings = stack.undo();
        REQUIRE(settings.size() == 1);
        CHECK(std::holds_alternative<aegis::editor::ImportSettingsEdit>(settings.front()));
        CHECK(oldRoughness(stack.undo()) == 0.1);
        CHECK(field(stack.undo()).entity == entityA);
        CHECK_FALSE(stack.canUndo());
    }

    TEST_CASE("an entry that edits both keeps its title and its document edits")
    {
        UndoStack other;
        {
            const UndoGroup group{ other, "Both" };
            other.record(roughnessEdit(0.1, 0.2));
            other.record(edit(entityA, "value", 1.0f, 2.0f));
            other.record(aegis::editor::MaterialModeEdit{ .material = 1, .newCullMode = aegis::rhi::CullMode::None });
        }
        UndoStack stack;
        stack.appendDocumentEdits(std::move(other));

        CHECK(stack.nextUndoTitle() == "Both");
        const auto entry = stack.undo();
        REQUIRE(entry.size() == 2);
        CHECK(std::holds_alternative<aegis::editor::MaterialEdit>(entry[0]));
        CHECK(std::holds_alternative<aegis::editor::MaterialModeEdit>(entry[1]));
        CHECK_FALSE(stack.canUndo());
    }

    TEST_CASE("leaves out what the other history could redo")
    {
        UndoStack other;
        other.record(roughnessEdit(0.1, 0.2));
        other.record(roughnessEdit(0.2, 0.3));
        (void)other.undo();
        UndoStack stack;
        stack.appendDocumentEdits(std::move(other));

        CHECK_FALSE(stack.canRedo());
        CHECK(oldRoughness(stack.undo()) == 0.1);
        CHECK_FALSE(stack.canUndo());
    }

    TEST_CASE("drops its redo side only if something is appended")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        stack.record(edit(entityA, "value", 2.0f, 3.0f));
        (void)stack.undo();
        UndoStack other;
        other.record(edit(entityB, "value", 1.0f, 2.0f));
        SUBCASE("nothing")
        {
            stack.appendDocumentEdits(std::move(other));
            CHECK(std::get<float>(field(stack.nextRedo()).newValue) == 3.0f);
            CHECK(std::get<float>(field(stack.nextUndo()).newValue) == 2.0f);
        }
        SUBCASE("an entry")
        {
            other.record(roughnessEdit(0.1, 0.2));
            stack.appendDocumentEdits(std::move(other));
            CHECK_FALSE(stack.canRedo());
            CHECK(oldRoughness(stack.undo()) == 0.1);
            CHECK(std::get<float>(field(stack.nextUndo()).newValue) == 2.0f);
        }
    }

    TEST_CASE("the next edit extends no appended entry")
    {
        UndoStack other;
        UndoStack stack;
        SUBCASE("of a drag still going")
        {
            other.record(roughnessEdit(0.1, 0.2), true);
        }
        SUBCASE("of a drag below an undone entry")
        {
            other.record(roughnessEdit(0.1, 0.2), true);
            other.record(edit(entityA, "value", 1.0f, 2.0f));
            (void)other.undo();
        }
        stack.appendDocumentEdits(std::move(other));
        stack.record(roughnessEdit(0.2, 0.3), true);

        CHECK(oldRoughness(stack.undo()) == 0.2);
        CHECK(oldRoughness(stack.undo()) == 0.1);
    }

    TEST_CASE("a continuous group does not extend an appended entry of its title")
    {
        UndoStack stack;
        {
            const UndoGroup group{ stack, "Drag", true };
            stack.record(edit(entityA, "value", 1.0f, 2.0f), true);
        }
        UndoStack other;
        {
            const UndoGroup group{ other, "Drag", true };
            other.record(roughnessEdit(0.1, 0.2), true);
        }
        stack.appendDocumentEdits(std::move(other));
        {
            const UndoGroup group{ stack, "Drag", true };
            stack.record(edit(entityA, "value", 2.0f, 3.0f), true);
        }

        CHECK(std::get<float>(field(stack.undo()).oldValue) == 2.0f);
        CHECK(oldRoughness(stack.undo()) == 0.1);
    }

    TEST_CASE("keeps the newest maxDepth entries")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        stack.record(edit(entityB, "value", 1.0f, 2.0f));
        UndoStack other;
        for (std::size_t i = 0; i < UndoStack::maxDepth - 1; ++i)
            other.record(roughnessEdit(static_cast<double>(i), static_cast<double>(i + 1)));
        stack.appendDocumentEdits(std::move(other));

        std::size_t entries = 0;
        StableId oldest;
        for (auto entry = stack.undo(); !entry.empty(); entry = stack.undo())
        {
            ++entries;
            if (const auto* first = std::get_if<FieldEdit>(&entry.front()))
                oldest = first->entity;
        }
        CHECK(entries == UndoStack::maxDepth);
        CHECK(oldest == entityB);
    }

    TEST_CASE("leaves the world as saved or unsaved as it was")
    {
        UndoStack stack;
        stack.record(edit(entityA, "value", 1.0f, 2.0f));
        UndoStack other;
        other.record(edit(entityB, "value", 1.0f, 2.0f));
        other.record(roughnessEdit(0.1, 0.2));
        SUBCASE("saved")
        {
            stack.markSaved();
            stack.appendDocumentEdits(std::move(other));
            CHECK_FALSE(stack.worldDirty());
            (void)stack.undo();
            CHECK_FALSE(stack.worldDirty());
            (void)stack.undo();
            CHECK(stack.worldDirty());
        }
        SUBCASE("unsaved")
        {
            stack.appendDocumentEdits(std::move(other));
            CHECK(stack.worldDirty());
            (void)stack.undo();
            (void)stack.undo();
            CHECK_FALSE(stack.worldDirty());
        }
        SUBCASE("saved on the redo side, which is dropped")
        {
            stack.markSaved();
            (void)stack.undo();
            CHECK(stack.worldDirty());
            stack.appendDocumentEdits(std::move(other));
            CHECK(stack.worldDirty());
            (void)stack.undo();
            CHECK(stack.worldDirty());
        }
        SUBCASE("saved on the redo side, with only document edits between")
        {
            stack.record(roughnessEdit(0.0, 0.1));
            stack.markSaved();
            (void)stack.undo();
            stack.appendDocumentEdits(std::move(other));
            CHECK_FALSE(stack.worldDirty());
        }
    }
}

TEST_SUITE("editor::applyEdit")
{
    TEST_CASE("undoing a field edit of a registered type restores the old value and redo reapplies it")
    {
        TypeRegistry types;
        registerHealth(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        const auto id = registry.get<StableId>(entity);
        auto& health = registry.add<Health>(entity);

        UndoStack stack;
        health.value = 40.0f; // The edit, already applied
        stack.record(edit(id, "value", 100.0f, 40.0f));

        const auto undone = stack.undo();
        REQUIRE_FALSE(undone.empty());
        CHECK(applyEdit(EditWorld{ types, registry }, undone.front(), EditSide::Old).has_value());
        CHECK(registry.get<Health>(entity).value == 100.0f);

        const auto redone = stack.redo();
        REQUIRE_FALSE(redone.empty());
        CHECK(applyEdit(EditWorld{ types, registry }, redone.front(), EditSide::New).has_value());
        CHECK(registry.get<Health>(entity).value == 40.0f);
    }

    TEST_CASE("fails when the entity or the component is gone")
    {
        TypeRegistry types;
        registerHealth(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        const auto id = registry.get<StableId>(entity);

        CHECK_FALSE(applyEdit(EditWorld{ types, registry }, edit(id, "value", 1.0f, 2.0f), EditSide::Old).has_value()); // No Health
        registry.destroyKeepingChildren(entity);
        CHECK_FALSE(applyEdit(EditWorld{ types, registry }, edit(id, "value", 1.0f, 2.0f), EditSide::Old).has_value());
    }

    TEST_CASE("fails for an unknown type or field")
    {
        TypeRegistry types;
        registerHealth(types);
        World world;
        auto& registry = world.registry();
        const auto entity = registry.create();
        registry.add<Health>(entity);
        const auto id = registry.get<StableId>(entity);

        auto badType = edit(id, "value", 1.0f, 2.0f);
        badType.type = "Mana";
        CHECK_FALSE(applyEdit(EditWorld{ types, registry }, badType, EditSide::Old).has_value());
        CHECK_FALSE(applyEdit(EditWorld{ types, registry }, edit(id, "mana", 1.0f, 2.0f), EditSide::Old).has_value());
    }
}
