#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;

namespace
{
using aegis::StableId;
using aegis::editor::EditorContext;
using aegis::editor::Inspected;
using aegis::ui::ControlId;
using aegis::world::World;
}

TEST_SUITE("editor::EditorContext")
{
    TEST_CASE("has no world and no selected entity at first")
    {
        EditorContext context;
        CHECK(context.world() == nullptr);
        CHECK_FALSE(context.selectedEntity());
    }

    TEST_CASE("selects an entity by its StableId")
    {
        World world;
        EditorContext context;
        context.setWorld(world);
        const auto entity = world.registry().create("Selected");
        context.select(entity);

        CHECK(context.selectedEntity() == entity);
        CHECK(context.isSelected(entity));
        CHECK(context.selection().active() == world.registry().get<StableId>(entity));
    }

    TEST_CASE("selecting null clears the selection")
    {
        World world;
        EditorContext context;
        context.setWorld(world);
        context.select(world.registry().create());
        context.select(aegis::world::Entity{});
        CHECK(context.selection().empty());
    }

    TEST_CASE("a destroyed entity is no longer the selected one")
    {
        World world;
        EditorContext context;
        context.setWorld(world);
        const auto entity = world.registry().create();
        context.select(entity);
        world.registry().destroyKeepingChildren(entity);

        CHECK_FALSE(context.selectedEntity());
        CHECK_FALSE(context.isSelected(entity));
    }

    TEST_CASE("the selection follows an entity recreated with the same StableId")
    {
        World world;
        EditorContext context;
        context.setWorld(world);
        auto& registry = world.registry();
        const auto original = registry.create("Original");
        const auto id = registry.get<StableId>(original);
        context.select(original);

        registry.destroyKeepingChildren(original);
        const auto restored = registry.createWithId(id.value, "Restored"); // What undo will do
        CHECK(context.selectedEntity() == restored);
    }

    TEST_CASE("switching to another world clears the selection")
    {
        World first;
        World second;
        EditorContext context;
        context.setWorld(first);
        context.select(first.registry().create());
        context.setWorld(first); // The same world keeps it
        CHECK_FALSE(context.selection().empty());

        context.setWorld(second);
        CHECK(context.selection().empty());
        CHECK(context.world() == &second);
    }

    TEST_CASE("hands out a scene request once")
    {
        EditorContext context;
        CHECK_FALSE(context.takeSceneRequest());
        context.requestOpenScene(5);
        context.requestOpenScene(7); // The later one wins
        CHECK(context.takeSceneRequest() == std::optional<std::uint64_t>{ 7 });
        CHECK_FALSE(context.takeSceneRequest());
    }
}

TEST_SUITE("editor::EditorContext play")
{
    TEST_CASE("keeps the selection in the play world and restores the edit world on exit")
    {
        World edit;
        World play;
        EditorContext context;
        context.setWorld(edit);
        const auto entity = edit.registry().create("Selected");
        const auto id = edit.registry().get<StableId>(entity);
        play.registry().createWithId(id.value, "Selected");
        context.select(entity);

        context.enterPlay(play);
        CHECK(context.playing());
        CHECK(context.world() == &play);
        CHECK(context.editWorld() == &edit);
        CHECK(context.selectedEntity() == play.registry().find(id));

        context.exitPlay();
        CHECK_FALSE(context.playing());
        CHECK(context.world() == &edit);
        CHECK(context.selectedEntity() == entity);
    }

    TEST_CASE("edits() names the play world's registry between enterPlay and exitPlay")
    {
        World edit;
        World play;
        aegis::reflect::TypeRegistry types;
        EditorContext context;
        context.setTypes(types);
        context.setWorld(edit);
        CHECK(&context.edits().registry == &edit.registry());

        context.enterPlay(play);
        CHECK(&context.edits().registry == &play.registry());

        context.exitPlay();
        CHECK(&context.edits().registry == &edit.registry());
    }

    TEST_CASE("edits() carries the types, the asset hooks, the opened files and the scene")
    {
        World world;
        aegis::reflect::TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types).has_value());
        EditorContext context;
        context.setTypes(types);
        context.setWorld(world);

        // Unset hooks leave EditWorld's defaults
        const auto bare = context.edits();
        CHECK(&bare.types == &types);
        CHECK_FALSE(bare.prepare);
        CHECK_FALSE(bare.applyMaterial);
        CHECK_FALSE(bare.applySockets);
        CHECK(bare.materials == &context.materials());
        CHECK(bare.uiDocuments == &context.uiDocuments());
        CHECK(bare.skeletons == &context.skeletons());
        CHECK(bare.importSettings == &context.importSettings());
        CHECK(bare.scene == 0);

        int prepared = 0;
        context.setAssetHooks(
            [&prepared](const aegis::reflect::TypeInfo&, void*) { ++prepared; },
            [](const aegis::editor::MaterialDocument&) -> std::expected<void, aegis::editor::Error> { return {}; },
            [](const aegis::editor::SkeletonDocument&) -> std::expected<void, aegis::editor::Error> { return {}; });
        context.setScene(7);
        const auto edits = context.edits();
        REQUIRE(edits.prepare);
        edits.prepare(*types.find<aegis::Transform>(), nullptr);
        CHECK(prepared == 1);
        CHECK(edits.applyMaterial);
        CHECK(edits.applySockets);
        CHECK(edits.scene == 7);
    }

    TEST_CASE("edits while playing have their own history and leave the edit world's dirty flag")
    {
        World edit;
        World play;
        EditorContext context;
        context.setWorld(edit);
        const auto entity = edit.registry().create("Renamed");
        context.undoStack().record(aegis::editor::RenameEdit{ .entity = edit.registry().get<StableId>(entity), .oldName = "Renamed", .newName = "Lamp" });
        context.undoStack().markSaved();
        CHECK_FALSE(context.unsaved());

        context.enterPlay(play);
        CHECK_FALSE(context.undoStack().canUndo());
        context.undoStack().record(aegis::editor::RenameEdit{ .entity = edit.registry().get<StableId>(entity), .oldName = "Lamp", .newName = "Torch" });
        CHECK_FALSE(context.unsaved());

        context.exitPlay();
        CHECK(context.undoStack().canUndo());
        CHECK_FALSE(context.undoStack().canRedo());
        CHECK_FALSE(context.unsaved());
    }

    TEST_CASE("an edit of a document made while playing is undone after Stop, before the edit world's own")
    {
        constexpr std::uint64_t saved{ 1 };
        constexpr std::uint64_t unsaved{ 2 };
        World edit;
        World play;
        aegis::reflect::TypeRegistry types;
        EditorContext context;
        context.setTypes(types);
        context.setWorld(edit);
        auto& materials = context.materials();
        for (const auto material : { saved, unsaved })
            (void)materials.open(material, std::format("materials/{}.material", material), aegis::serialize::MaterialFile{});
        const auto entity = edit.registry().create("Renamed");
        context.undoStack().record(aegis::editor::RenameEdit{ .entity = edit.registry().get<StableId>(entity), .oldName = "Renamed", .newName = "Lamp" });
        context.markSaved();

        context.enterPlay(play);
        const auto setRoughness = [&context](std::uint64_t material) {
            const aegis::editor::MaterialEdit change{ .material = material, .parameter = "roughness", .newValue = aegis::reflect::Node::makeNumber(0.5) };
            REQUIRE(applyEdit(context.edits(), change, aegis::editor::EditSide::New).has_value());
            context.undoStack().record(change);
        };
        setRoughness(saved);
        materials.find(saved)->markSaved();

        SUBCASE("saved while playing, it leaves nothing unsaved until it is undone")
        {
            context.exitPlay();
            CHECK_FALSE(context.unsaved());
            REQUIRE(applyEdits(context.edits(), context.undoStack().undo(), aegis::editor::EditSide::Old).empty());
            CHECK_FALSE(materials.find(saved)->parameter("roughness"));
            CHECK(context.unsaved());
            CHECK_FALSE(context.sceneUnsaved());
        }
        SUBCASE("not saved, it is unsaved until it is undone")
        {
            setRoughness(unsaved);
            context.exitPlay();
            CHECK(context.unsaved());
            CHECK_FALSE(context.sceneUnsaved());
            REQUIRE(applyEdits(context.edits(), context.undoStack().undo(), aegis::editor::EditSide::Old).empty());
            CHECK_FALSE(materials.find(unsaved)->parameter("roughness"));
            CHECK_FALSE(context.unsaved());
            (void)context.undoStack().undo();
        }
        REQUIRE(context.undoStack().canUndo());
        CHECK(std::holds_alternative<aegis::editor::RenameEdit>(context.undoStack().nextUndo().front()));
    }
}

TEST_SUITE("editor::EditorContext saving")
{
    TEST_CASE("saving while playing marks the edit world's history")
    {
        World edit;
        World play;
        EditorContext context;
        context.setWorld(edit);
        const auto entity = edit.registry().create("Renamed");
        context.undoStack().record(aegis::editor::RenameEdit{ .entity = edit.registry().get<StableId>(entity), .oldName = "Renamed", .newName = "Lamp" });
        CHECK(context.unsaved());

        context.enterPlay(play);
        context.markSaved();
        CHECK_FALSE(context.unsaved());
        context.exitPlay();
        CHECK_FALSE(context.unsaved());
    }

    TEST_CASE("another scene forgets the selection and the history")
    {
        World edit;
        EditorContext context;
        context.setWorld(edit);
        const auto entity = edit.registry().create("Renamed");
        context.select(entity);
        context.undoStack().record(aegis::editor::RenameEdit{ .entity = edit.registry().get<StableId>(entity), .oldName = "Renamed", .newName = "Lamp" });

        context.resetScene();
        CHECK(context.selection().empty());
        CHECK_FALSE(context.undoStack().canUndo());
        CHECK_FALSE(context.unsaved());
    }

    TEST_CASE("hands out an asset request once")
    {
        EditorContext context;
        CHECK_FALSE(context.takeAssetRequest());
        context.requestOpenAsset(5);
        context.requestOpenAsset(7); // The later one wins
        CHECK(context.takeAssetRequest() == std::optional<std::uint64_t>{ 7 });
        CHECK_FALSE(context.takeAssetRequest());
    }

    TEST_CASE("a rename or focus request is taken once")
    {
        EditorContext context;
        CHECK_FALSE(context.takeRenameRequest());
        CHECK_FALSE(context.takeFocusRequest());

        context.requestRename();
        CHECK_FALSE(context.takeFocusRequest());
        CHECK(context.takeRenameRequest());
        CHECK_FALSE(context.takeRenameRequest());

        context.requestFocus();
        context.requestFocus();
        CHECK(context.takeFocusRequest());
        CHECK_FALSE(context.takeFocusRequest());
    }
}

TEST_SUITE("editor::EditorContext inspected")
{
    constexpr std::uint64_t hud{ 0x4f1a9c0e7b2d5836 };

    TEST_CASE("shows the entities until a control is selected")
    {
        EditorContext context;
        CHECK(context.inspected() == Inspected::Entities);
        context.controlSelection().select(hud, ControlId{ 3 });
        CHECK(context.inspected() == Inspected::Controls);
    }

    TEST_CASE("shows the selection that changed last")
    {
        World world;
        EditorContext context;
        context.setWorld(world);
        const auto lamp = world.registry().create("Lamp");
        const auto helmet = world.registry().create("Helmet");

        context.select(lamp);
        context.controlSelection().select(hud, ControlId{ 3 });
        CHECK(context.inspected() == Inspected::Controls);

        // Selecting an entity again shows it, also the one that was selected already
        context.select(lamp);
        CHECK(context.inspected() == Inspected::Entities);
        context.controlSelection().toggle(hud, ControlId{ 4 });
        CHECK(context.inspected() == Inspected::Controls);
        context.selection().add(world.registry().get<StableId>(helmet));
        CHECK(context.inspected() == Inspected::Entities);
        context.controlSelection().assign(hud, std::array{ ControlId{ 3 }, ControlId{ 4 } });
        CHECK(context.inspected() == Inspected::Controls);

        // Clearing the entities (a click on no row) shows them too: the inspector's empty state
        context.selection().clear();
        CHECK(context.inspected() == Inspected::Entities);
    }

    TEST_CASE("pruning either selection doesn't switch it")
    {
        World world;
        EditorContext context;
        context.setWorld(world);
        const auto lamp = world.registry().create("Lamp");
        context.select(lamp);
        context.controlSelection().select(hud, ControlId{ 3 });

        // The selected entity is destroyed (a script in play mode): the controls stay inspected
        world.registry().destroyKeepingChildren(lamp);
        context.selection().prune(world.registry());
        CHECK(context.selection().empty());
        CHECK(context.inspected() == Inspected::Controls);

        context.select(world.registry().create("Helmet"));
        context.controlSelection().prune(aegis::ui::ControlTree{});
        CHECK(context.controlSelection().empty());
        CHECK(context.inspected() == Inspected::Entities);
    }

    TEST_CASE("finds the tree a document's window draws while the window is open")
    {
        EditorContext context;
        const aegis::ui::ControlTree tree;
        bool drawn = true;
        context.setWindowCanvas(hud, [&]() -> const aegis::ui::ControlTree* { return drawn ? &tree : nullptr; });
        CHECK(context.windowCanvas(hud) == &tree);
        CHECK(context.windowCanvas(hud + 1) == nullptr);
        drawn = false; // The window is hidden
        CHECK(context.windowCanvas(hud) == nullptr);
        drawn = true;
        context.setWindowCanvas(hud, {});
        CHECK(context.windowCanvas(hud) == nullptr);
    }

    TEST_CASE("hands out a UI mode request once, the last one of the frame")
    {
        EditorContext context;
        CHECK_FALSE(context.takeUiModeRequest());
        context.requestUiMode(7);
        context.requestUiMode(hud);
        CHECK(context.takeUiModeRequest() == hud);
        CHECK_FALSE(context.takeUiModeRequest());
    }
}
