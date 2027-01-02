#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.editor.core;
import aegis.reflect;
import aegis.world;
import test_support;

namespace
{
using aegis::assets::AssetId;
using aegis::assets::Sidecar;
using aegis::assets::writeSidecar;
using aegis::editor::applyEdits;
using aegis::editor::changeImportSetting;
using aegis::editor::EditorContext;
using aegis::editor::EditSide;
using aegis::editor::editTitle;
using aegis::editor::EditWorld;
using aegis::editor::ErrorCode;
using aegis::editor::ImportSetting;
using aegis::editor::ImportSettingsDocument;
using aegis::editor::ImportSettingsDocuments;
using aegis::editor::ImportSettingsEdit;
using aegis::editor::UndoStack;
using aegis::world::World;

constexpr std::uint64_t painting{ 0x0b1f5c3de8a97264 };
constexpr std::uint64_t crate{ 0x7a40d9e2c5b81f36 };
constexpr std::string_view label{ "Texture/Label" };
constexpr std::string_view wood{ "Texture/Wood" };

auto paintingSidecar(std::optional<bool> srgb) -> Sidecar
{
    Sidecar sidecar{ .id = AssetId{ painting }, .importer = "texture" };
    sidecar.settings.srgb = srgb;
    return sidecar;
}

// The sidecar of a model with two embedded textures, of which Label is linear, a scale and a socket.
auto crateSidecar() -> Sidecar
{
    Sidecar sidecar{ .id = AssetId{ crate }, .importer = "model" };
    sidecar.settings.scale = 0.01;
    sidecar.subAssets = { { std::string{ label }, AssetId{ 1 } }, { std::string{ wood }, AssetId{ 2 } }, { "Skeleton/lid", AssetId{ 3 } } };
    sidecar.partSettings[std::string{ label }].srgb = false;
    sidecar.partSockets["Skeleton/lid"] = { { .name = "Hinge", .joint = "lid" } };
    return sidecar;
}

auto paintingDocument(std::optional<bool> srgb = true) -> ImportSettingsDocument
{
    return { painting, "textures/painting.png", paintingSidecar(srgb) };
}

auto crateDocument() -> ImportSettingsDocument
{
    return { crate, "models/crate.glb", crateSidecar() };
}
}

TEST_SUITE("editor::ImportSettingsDocument")
{
    TEST_CASE("shows the settings of its sidecar, none for the default")
    {
        const auto document = crateDocument();
        CHECK(document.fileName() == "crate.glb");
        CHECK(document.sidecarName() == "crate.glb.meta");
        CHECK(document.value(label, ImportSetting::Srgb) == false);
        CHECK_FALSE(document.value(wood, ImportSetting::Srgb));
        CHECK_FALSE(document.value({}, ImportSetting::Srgb));
        CHECK_FALSE(document.value({}, ImportSetting::StrictNames));
        CHECK_FALSE(document.dirty());
        CHECK(document.editable());
        CHECK(paintingDocument(true).value({}, ImportSetting::Srgb) == true);
    }

    TEST_CASE("is dirty while a setting differs from the saved one, and so is its part")
    {
        auto document = crateDocument();
        CHECK(document.set(wood, ImportSetting::Srgb, true));
        CHECK_FALSE(document.set(wood, ImportSetting::Srgb, true));
        CHECK(document.dirty());
        CHECK(document.dirty(wood));
        CHECK_FALSE(document.dirty(label));
        CHECK_FALSE(document.dirty(""));

        CHECK(document.set({}, ImportSetting::StrictNames, true));
        CHECK(document.dirty(""));
        CHECK(document.set({}, ImportSetting::StrictNames, false)); // Off is the default
        CHECK_FALSE(document.value({}, ImportSetting::StrictNames));
        CHECK_FALSE(document.dirty(""));

        CHECK(document.set(wood, ImportSetting::Srgb, std::nullopt));
        CHECK_FALSE(document.dirty());

        document.set(label, ImportSetting::Srgb, std::nullopt); // A saved setting taken away
        CHECK(document.dirty(label));
        document.revert();
        CHECK_FALSE(document.dirty());
        CHECK(document.value(label, ImportSetting::Srgb) == false);
    }

    TEST_CASE("writes only what was edited into the sidecar")
    {
        auto document = crateDocument();
        document.set(wood, ImportSetting::Srgb, false);
        document.set({}, ImportSetting::StrictNames, true);

        // The file on disk has another scale and another setting of Label by now
        auto sidecar = crateSidecar();
        sidecar.settings.scale = 2.0;
        sidecar.partSettings[std::string{ label }].srgb = true;
        auto expected = sidecar;
        expected.settings.strictNames = true;
        expected.partSettings[std::string{ wood }].srgb = false;
        document.writeTo(sidecar);
        CHECK(sidecar == expected);

        auto unchanged = crateSidecar();
        crateDocument().writeTo(unchanged);
        CHECK(unchanged == crateSidecar());
    }

    TEST_CASE("a part back at the default leaves no trace in the sidecar")
    {
        auto document = crateDocument();
        document.set(label, ImportSetting::Srgb, std::nullopt);
        auto sidecar = crateSidecar();
        document.writeTo(sidecar);
        CHECK(sidecar.partSettings.empty());
        CHECK_FALSE(writeSidecar(sidecar).contains("srgb"));

        // Another setting of the part keeps its entry
        auto scaled = crateSidecar();
        scaled.partSettings[std::string{ label }].scale = 3.0;
        document.writeTo(scaled);
        CHECK(scaled.partSettings.at(std::string{ label }) == aegis::assets::ImportSettings{ .scale = 3.0 });
    }

    TEST_CASE("follows its sidecar on disk, and keeps an edited setting")
    {
        auto document = crateDocument();
        auto changed = crateSidecar();
        changed.partSettings[std::string{ label }].srgb = true;
        CHECK_FALSE(document.reload(changed));
        CHECK(document.value(label, ImportSetting::Srgb) == true);
        CHECK_FALSE(document.dirty());

        document.set(wood, ImportSetting::Srgb, false);
        CHECK_FALSE(document.reload(changed)); // The same again: nothing changed under the edit
        changed.partSettings.clear();
        changed.settings.strictNames = true;
        CHECK(document.reload(changed));
        CHECK(document.value(wood, ImportSetting::Srgb) == false);
        CHECK_FALSE(document.value(label, ImportSetting::Srgb));
        CHECK(document.value({}, ImportSetting::StrictNames) == true);
        CHECK(document.dirty(wood));
        CHECK_FALSE(document.dirty(label));
        CHECK_FALSE(document.dirty(""));
    }

    TEST_CASE("a reload with the sidecar just saved leaves nothing unsaved and no change on disk")
    {
        auto document = crateDocument();
        document.set(label, ImportSetting::Srgb, std::nullopt);
        document.set(wood, ImportSetting::Srgb, true);
        auto sidecar = crateSidecar();
        document.writeTo(sidecar);
        CHECK_FALSE(document.reload(sidecar));
        CHECK_FALSE(document.dirty());
        CHECK(document.value(wood, ImportSetting::Srgb) == true);
    }

    TEST_CASE("drops its edits once its file is gone, until a reload brings it back")
    {
        auto document = paintingDocument();
        CHECK_FALSE(document.markRemoved());
        CHECK_FALSE(document.editable());
        CHECK_FALSE(document.reload(paintingSidecar(true)));
        CHECK(document.editable());

        document.set({}, ImportSetting::Srgb, false);
        CHECK(document.markRemoved());
        CHECK_FALSE(document.dirty());
        CHECK(document.value({}, ImportSetting::Srgb) == true);

        document.reload(paintingSidecar(std::nullopt));
        CHECK_FALSE(document.removed());
        CHECK_FALSE(document.value({}, ImportSetting::Srgb));

        document.setReadOnlyReason("it has comments");
        CHECK_FALSE(document.editable());
    }
}

TEST_SUITE("editor::ImportSettingsDocuments")
{
    TEST_CASE("keep the edits of a file opened again, and list and revert the unsaved ones")
    {
        ImportSettingsDocuments documents;
        CHECK(documents.find(painting) == nullptr);
        documents.open(painting, "textures/painting.png", paintingSidecar(true)).set({}, ImportSetting::Srgb, false);
        documents.open(crate, "models/crate.glb", crateSidecar());

        const auto& again = documents.open(painting, "textures/painting.png", paintingSidecar(true));
        CHECK(again.value({}, ImportSetting::Srgb) == false);
        CHECK(documents.all().size() == 2);
        CHECK(documents.dirty());
        REQUIRE(documents.unsaved().size() == 1);
        CHECK(documents.unsaved().front()->asset() == painting);

        documents.revert();
        CHECK_FALSE(documents.dirty());
        CHECK(documents.unsaved().empty());
    }
}

TEST_SUITE("editor::changeImportSetting")
{
    struct Fixture
    {
        World world;
        aegis::reflect::TypeRegistry types;
        ImportSettingsDocuments documents;
        UndoStack history;
        EditWorld edits{ .types = types, .registry = world.registry(), .importSettings = &documents };

        auto undo() -> void
        {
            CHECK(applyEdits(edits, history.nextUndo(), EditSide::Old).empty());
            (void)history.undo();
        }
        auto redo() -> void
        {
            CHECK(applyEdits(edits, history.nextRedo(), EditSide::New).empty());
            (void)history.redo();
        }
    };

    TEST_CASE("changes the file's document alone, and undo and redo it")
    {
        Fixture test;
        auto& document = test.documents.open(painting, "textures/painting.png", paintingSidecar(std::nullopt));
        REQUIRE(changeImportSetting(test.edits, test.history, painting, {}, ImportSetting::Srgb, false));
        CHECK(document.value({}, ImportSetting::Srgb) == false);
        CHECK(test.history.dirty());
        CHECK_FALSE(test.history.worldDirty());

        test.undo();
        CHECK_FALSE(document.value({}, ImportSetting::Srgb));
        CHECK_FALSE(document.dirty());
        test.redo();
        CHECK(document.value({}, ImportSetting::Srgb) == false);
    }

    TEST_CASE("an undo after a save makes the document unsaved again")
    {
        Fixture test;
        auto& document = test.documents.open(painting, "textures/painting.png", paintingSidecar(true));
        REQUIRE(changeImportSetting(test.edits, test.history, painting, {}, ImportSetting::Srgb, false));
        document.reload(paintingSidecar(false));
        CHECK_FALSE(document.dirty());
        test.undo();
        CHECK(document.dirty());
        CHECK(document.value({}, ImportSetting::Srgb) == true);
    }

    TEST_CASE("records an edit per part of a file, and none for the value it has")
    {
        Fixture test;
        auto& document = test.documents.open(crate, "models/crate.glb", crateSidecar());
        REQUIRE(changeImportSetting(test.edits, test.history, crate, label, ImportSetting::Srgb, true));
        REQUIRE(changeImportSetting(test.edits, test.history, crate, wood, ImportSetting::Srgb, false));
        test.undo();
        CHECK(document.value(label, ImportSetting::Srgb) == true);
        CHECK_FALSE(document.value(wood, ImportSetting::Srgb));
        CHECK(document.dirty(label));
        CHECK_FALSE(document.dirty(wood));
        test.undo();
        CHECK_FALSE(test.history.canUndo());

        REQUIRE(changeImportSetting(test.edits, test.history, crate, label, ImportSetting::Srgb, false));
        CHECK_FALSE(test.history.canUndo());
    }

    TEST_CASE("titles name the file, the embedded texture and the setting")
    {
        World world;
        const auto title = [&world](const ImportSettingsEdit& edit) { return editTitle(edit, world.registry()); };
        CHECK(title({ .file = "painting.png" }) == "Change 'painting.png' sRGB");
        CHECK(title({ .file = "crate.glb", .part = std::string{ label } }) == "Change 'crate.glb' Texture/Label sRGB");
        CHECK(title({ .file = "crate.glb", .setting = ImportSetting::StrictNames }) == "Change 'crate.glb' Strict Names");
    }

    TEST_CASE("is refused for a read-only file, one that is gone and one that is not open")
    {
        Fixture test;
        auto& document = test.documents.open(painting, "textures/painting.png", paintingSidecar(true));
        document.setReadOnlyReason("it has comments");
        const auto readOnly = changeImportSetting(test.edits, test.history, painting, {}, ImportSetting::Srgb, false);
        REQUIRE_FALSE(readOnly);
        CHECK(readOnly.error().code == ErrorCode::NotEditable);
        CHECK(readOnly.error().message.contains("it has comments"));

        document.setReadOnlyReason({});
        document.markRemoved();
        const auto removed = changeImportSetting(test.edits, test.history, painting, {}, ImportSetting::Srgb, false);
        REQUIRE_FALSE(removed);
        CHECK(removed.error().code == ErrorCode::MissingSettings);
        CHECK(document.value({}, ImportSetting::Srgb) == true);

        const auto unopened = changeImportSetting(test.edits, test.history, crate, {}, ImportSetting::StrictNames, true);
        REQUIRE_FALSE(unopened);
        CHECK(unopened.error().code == ErrorCode::MissingSettings);
        CHECK_FALSE(test.history.canUndo());
    }

    TEST_CASE("undo and redo step over the edits of a file that is gone and reach the entries before them")
    {
        Fixture test;
        auto& gone = test.documents.open(painting, "textures/painting.png", paintingSidecar(true));
        auto& kept = test.documents.open(crate, "models/crate.glb", crateSidecar());
        REQUIRE(changeImportSetting(test.edits, test.history, crate, label, ImportSetting::Srgb, true));
        REQUIRE(changeImportSetting(test.edits, test.history, painting, {}, ImportSetting::Srgb, false));
        gone.markRemoved();

        const test_support::LogCapture log;
        test.undo();
        CHECK(gone.value({}, ImportSetting::Srgb) == true);
        CHECK(log.count("painting.png") == 1);
        test.undo();
        CHECK(kept.value(label, ImportSetting::Srgb) == false);
        test.redo();
        CHECK(kept.value(label, ImportSetting::Srgb) == true);
        test.redo();
        CHECK(gone.value({}, ImportSetting::Srgb) == true);
        CHECK(log.count("painting.png") == 2);
    }

    TEST_CASE("leaves the editor with unsaved changes until the settings are saved")
    {
        World world;
        const aegis::reflect::TypeRegistry types;
        EditorContext context;
        context.setTypes(types);
        context.setWorld(world);
        auto& document = context.importSettings().open(painting, "textures/painting.png", paintingSidecar(true));
        CHECK_FALSE(context.unsaved());
        REQUIRE(changeImportSetting(context.edits(), context.undoStack(), painting, {}, ImportSetting::Srgb, false));
        CHECK(context.unsaved());
        CHECK_FALSE(context.sceneUnsaved());
        context.undoStack().clear(); // Another scene
        CHECK(context.unsaved());
        document.reload(paintingSidecar(false));
        CHECK_FALSE(context.unsaved());
    }
}
