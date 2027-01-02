#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.editor.core;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;

namespace
{
using aegis::editor::applyEdit;
using aegis::editor::applyEdits;
using aegis::editor::checkControlName;
using aegis::editor::ControlFieldEdit;
using aegis::editor::ControlMoveEdit;
using aegis::editor::ControlRenameEdit;
using aegis::editor::ControlSelection;
using aegis::editor::ControlSubtreeEdit;
using aegis::editor::deleteControlEdit;
using aegis::editor::duplicateControlEdit;
using aegis::editor::Edit;
using aegis::editor::editControlFields;
using aegis::editor::EditedUiDocument;
using aegis::editor::EditedUiDocuments;
using aegis::editor::EditSide;
using aegis::editor::editTitle;
using aegis::editor::EditWorld;
using aegis::editor::ErrorCode;
using aegis::editor::moveControlEdit;
using aegis::editor::newControlEdit;
using aegis::editor::newControlId;
using aegis::editor::newUiDocumentPath;
using aegis::editor::newUiDocumentText;
using aegis::editor::offsetsKeepingRect;
using aegis::editor::renameControl;
using aegis::editor::selectedRoots;
using aegis::editor::UndoStack;
using aegis::editor::uniqueChildName;
using aegis::editor::VectorElements;
using aegis::reflect::TypeRegistry;
using aegis::reflect::Value;
using aegis::ui::Control;
using aegis::ui::ControlId;
using aegis::ui::Label;
using aegis::world::World;

constexpr std::uint64_t hud{ 0x4f1a9c0e7b2d5836 };
constexpr std::uint64_t pause{ 0x2c7e91d04b6a3f15 };
constexpr ControlId root{ 1 };
constexpr ControlId hudRow{ 2 };
constexpr ControlId score{ 3 };
constexpr ControlId best{ 4 };

// A sparse, hand-written document, as the samples' hud.ui is: few fields, keys left out
constexpr std::string_view hudText = R"({
  "type": "UiDocument",
  "id": "4f1a9c0e7b2d5836",
  "version": 1,
  "types": { "Control": 1, "Label": 1 },
  "root": {
    "id": "0000000000000001",
    "name": "Root",
    "type": "Control",
    "children": [
      {
        "id": "0000000000000002",
        "name": "Hud",
        "type": "Control",
        "children": [
          { "id": "0000000000000003", "name": "Score", "type": "Label", "fields": { "text": "0" } },
          { "id": "0000000000000004", "name": "Best", "type": "Label", "fields": { "text": "99" } }
        ]
      }
    ]
  }
})";

auto controlTypes() -> TypeRegistry
{
    TypeRegistry types;
    REQUIRE(aegis::ui::registerControls(types).has_value());
    return types;
}

auto parse(std::string_view text, const TypeRegistry& types) -> aegis::serialize::UiDocument
{
    auto document = aegis::serialize::parseUiDocument(text, types);
    REQUIRE(document.has_value());
    return std::move(*document);
}

auto openHud(const TypeRegistry& types) -> EditedUiDocument
{
    auto document = EditedUiDocument::create(hud, "ui/hud.ui", parse(hudText, types), types);
    REQUIRE(document.has_value());
    return std::move(*document);
}

auto labelText(const EditedUiDocument& document, ControlId id) -> std::string
{
    const auto* label = dynamic_cast<const Label*>(document.tree().find(id));
    REQUIRE(label);
    return label->text();
}

auto nameOf(const EditedUiDocument& document, ControlId id) -> std::string
{
    const auto* control = document.tree().find(id);
    REQUIRE(control);
    return control->name();
}

auto textEdit(std::string_view oldText, std::string_view newText) -> ControlFieldEdit
{
    return ControlFieldEdit{
        .document = hud,
        .file = "hud.ui",
        .control = score,
        .name = "Score",
        .type = "Label",
        .field = "text",
        .oldValue = Value{ std::string{ oldText } },
        .newValue = Value{ std::string{ newText } },
    };
}

auto renameEdit(ControlId control, std::string_view oldName, std::string_view newName) -> ControlRenameEdit
{
    return ControlRenameEdit{ .document = hud, .file = "hud.ui", .control = control, .oldName = std::string{ oldName }, .newName = std::string{ newName } };
}

// The editor's documents and history around one open hud.ui
struct Fixture
{
    World world;
    TypeRegistry types{ controlTypes() };
    EditedUiDocuments documents;
    EditWorld edits{ .types = types, .registry = world.registry(), .uiDocuments = &documents };
    UndoStack history;

    Fixture() { REQUIRE(documents.open(hud, "ui/hud.ui", parse(hudText, types), types).has_value()); }

    auto document() -> EditedUiDocument& { return *documents.find(hud); }

    // Applies 'edit' and records it, as the panels do
    void perform(Edit edit, bool continuous = false)
    {
        REQUIRE(applyEdit(edits, edit, EditSide::New).has_value());
        history.record(std::move(edit), continuous);
    }
    void undo() { REQUIRE(applyEdits(edits, history.undo(), EditSide::Old).empty()); }
    void redo() { REQUIRE(applyEdits(edits, history.redo(), EditSide::New).empty()); }
};
}

TEST_SUITE("editor::EditedUiDocument")
{
    TEST_CASE("opens a sparse file clean, with its canonical text as the saved one")
    {
        const auto types = controlTypes();
        const auto document = openHud(types);
        CHECK(document.asset() == hud);
        CHECK(document.path() == "ui/hud.ui");
        CHECK(document.fileName() == "hud.ui");
        CHECK(labelText(document, score) == "0");
        CHECK(document.savedText() != hudText);
        CHECK_FALSE(document.dirty(types));
    }

    TEST_CASE("text of an unedited document is the bytes writeUiDocument wrote")
    {
        const auto types = controlTypes();
        const auto tree = aegis::serialize::instantiate(parse(hudText, types), types);
        REQUIRE(tree.has_value());
        const auto saved = aegis::serialize::saveUiDocument(*tree, types, hud);
        REQUIRE(saved.has_value());
        const std::string written = aegis::serialize::writeUiDocument(*saved).value();

        auto document = EditedUiDocument::create(hud, "hud.ui", parse(written, types), types);
        REQUIRE(document.has_value());
        const auto text = document->text(types);
        REQUIRE(text.has_value());
        CHECK(*text == written);
        CHECK(document->savedText() == written);
    }

    TEST_CASE("is dirty after a change to its tree and clean when it is changed back or saved")
    {
        const auto types = controlTypes();
        auto document = openHud(types);
        dynamic_cast<Label*>(document.tree().find(score))->setText("10");
        document.markChanged();
        CHECK(document.dirty(types));

        dynamic_cast<Label*>(document.tree().find(score))->setText("0");
        document.markChanged();
        CHECK_FALSE(document.dirty(types));

        dynamic_cast<Label*>(document.tree().find(score))->setText("10");
        document.markChanged();
        const auto text = document.text(types);
        REQUIRE(text.has_value());
        document.markSaved(*text);
        CHECK_FALSE(document.dirty(types));
    }

    TEST_CASE("revert restores the saved tree")
    {
        const auto types = controlTypes();
        auto document = openHud(types);
        dynamic_cast<Label*>(document.tree().find(score))->setText("10");
        document.tree().find(best)->setName("Highscore");
        document.markChanged();

        const auto reverted = document.revert(types);
        REQUIRE(reverted.has_value());
        CHECK(*reverted);
        CHECK(labelText(document, score) == "0");
        CHECK(nameOf(document, best) == "Best");
        CHECK_FALSE(document.dirty(types));

        const auto again = document.revert(types);
        REQUIRE(again.has_value());
        CHECK_FALSE(*again);
    }

    TEST_CASE("a reload replaces the tree and the saved text")
    {
        const auto types = controlTypes();
        auto document = openHud(types);
        dynamic_cast<Label*>(document.tree().find(score))->setText("10");
        document.markChanged();

        std::string changed{ hudText };
        changed.replace(changed.find(R"("99")"), 4, R"("42")");
        REQUIRE(document.reload(parse(changed, types), types).has_value());
        CHECK(labelText(document, score) == "0");
        CHECK(labelText(document, best) == "42");
        CHECK_FALSE(document.dirty(types));
    }
}

TEST_SUITE("editor::EditedUiDocuments")
{
    TEST_CASE("a moved file's document has the new name and keeps its edits")
    {
        const auto types = controlTypes();
        EditedUiDocuments documents;
        auto opened = documents.open(hud, "ui/hud.ui", parse(hudText, types), types);
        REQUIRE(opened.has_value());
        dynamic_cast<Label*>((*opened)->tree().find(score))->setText("10");
        (*opened)->markChanged();

        (*opened)->setPath("menus/main.ui");
        CHECK((*opened)->path() == "menus/main.ui");
        CHECK((*opened)->fileName() == "main.ui");
        CHECK(labelText(**opened, score) == "10");
        CHECK((*opened)->dirty(types));
    }

    TEST_CASE("a UI document holds its loaded asset while no window or scene does")
    {
        using aegis::serialize::UiDocument;
        const auto types = controlTypes();
        EditedUiDocuments documents;
        std::weak_ptr<UiDocument> loaded;
        {
            const auto window = aegis::assets::AssetRef<UiDocument>::ready(aegis::assets::AssetId{ hud }, std::make_shared<UiDocument>(parse(hudText, types)));
            loaded = window.shared();
            auto opened = documents.open(hud, "ui/hud.ui", parse(hudText, types), types);
            REQUIRE(opened.has_value());
            (*opened)->keepLoaded(window);
        }
        CHECK_FALSE(loaded.expired());
    }

    TEST_CASE("keeps a document's edits when it is opened again")
    {
        const auto types = controlTypes();
        EditedUiDocuments documents;
        auto opened = documents.open(hud, "ui/hud.ui", parse(hudText, types), types);
        REQUIRE(opened.has_value());
        dynamic_cast<Label*>((*opened)->tree().find(score))->setText("10");
        (*opened)->markChanged();

        auto again = documents.open(hud, "ui/hud.ui", parse(hudText, types), types);
        REQUIRE(again.has_value());
        CHECK(*again == *opened);
        CHECK(labelText(**again, score) == "10");
        CHECK(documents.find(hud) == *opened);
        CHECK_FALSE(documents.find(pause));
    }

    TEST_CASE("lists and reverts the documents with unsaved changes")
    {
        const auto types = controlTypes();
        EditedUiDocuments documents;
        auto opened = documents.open(hud, "ui/hud.ui", parse(hudText, types), types);
        REQUIRE(opened.has_value());
        REQUIRE(documents.open(pause, "ui/pause.ui", parse(hudText, types), types).has_value());
        CHECK_FALSE(documents.dirty(types));

        (*opened)->tree().find(score)->setName("Points");
        (*opened)->markChanged();
        CHECK(documents.dirty(types));
        REQUIRE(documents.unsaved(types).size() == 1);
        CHECK(documents.unsaved(types).front()->asset() == hud);

        const auto reverted = documents.revert(types);
        REQUIRE(reverted.has_value());
        CHECK(*reverted == std::vector<std::uint64_t>{ hud });
        CHECK_FALSE(documents.dirty(types));
        CHECK(nameOf(**opened, score) == "Score");
    }

    TEST_CASE("refuses a document that does not instantiate")
    {
        // A tree saveUiDocument refuses (two controls with one ID) can't be captured as the saved text
        const auto types = controlTypes();
        std::string text{ hudText };
        auto document = parse(text, types);
        document.root.children.front().children.back().id = 3;
        EditedUiDocuments documents;
        const auto opened = documents.open(hud, "ui/hud.ui", document, types);
        REQUIRE_FALSE(opened.has_value());
        CHECK(opened.error().code == ErrorCode::SerializeFailed);
        CHECK_FALSE(documents.find(hud));
    }
}

TEST_SUITE("editor::ControlFieldEdit")
{
    TEST_CASE("a field edit and a rename apply, undo and redo")
    {
        Fixture f;
        f.perform(textEdit("0", "10"));
        f.perform(renameEdit(score, "Score", "Points"));
        CHECK(labelText(f.document(), score) == "10");
        CHECK(nameOf(f.document(), score) == "Points");
        CHECK(f.document().dirty(f.types));

        f.undo();
        CHECK(nameOf(f.document(), score) == "Score");
        CHECK(labelText(f.document(), score) == "10");
        f.undo();
        CHECK(labelText(f.document(), score) == "0");
        CHECK_FALSE(f.document().dirty(f.types));
        CHECK_FALSE(f.history.canUndo());

        f.redo();
        f.redo();
        CHECK(labelText(f.document(), score) == "10");
        CHECK(nameOf(f.document(), score) == "Points");
        CHECK(f.document().dirty(f.types));
    }

    TEST_CASE("a drag's continuous field edits merge into one entry")
    {
        Fixture f;
        const auto offset = [](float from, float to) {
            return ControlFieldEdit{
                .document = hud,
                .file = "hud.ui",
                .control = best,
                .name = "Best",
                .type = "Label",
                .field = "offsetLeft",
                .oldValue = Value{ from },
                .newValue = Value{ to },
            };
        };
        f.perform(offset(0.0f, 4.0f), true);
        f.perform(offset(4.0f, 8.0f), true);
        f.perform(offset(8.0f, 12.0f), true);
        f.history.seal();
        CHECK(f.document().tree().find(best)->offsets().left == 12.0f);

        const auto entry = f.history.nextUndo();
        REQUIRE(entry.size() == 1);
        const auto& merged = std::get<ControlFieldEdit>(entry.front());
        CHECK(merged.oldValue == Value{ 0.0f });
        CHECK(merged.newValue == Value{ 12.0f });

        f.undo();
        CHECK(f.document().tree().find(best)->offsets().left == 0.0f);
        CHECK_FALSE(f.history.canUndo());
        CHECK_FALSE(f.document().dirty(f.types));
    }

    TEST_CASE("typing a name merges into one rename")
    {
        Fixture f;
        f.perform(renameEdit(score, "Score", "P"), true);
        f.perform(renameEdit(score, "P", "Po"), true);
        f.perform(renameEdit(score, "Po", "Points"), false);
        const auto entry = f.history.nextUndo();
        REQUIRE(entry.size() == 1);
        CHECK(std::get<ControlRenameEdit>(entry.front()).oldName == "Score");
        f.undo();
        CHECK(nameOf(f.document(), score) == "Score");
    }

    TEST_CASE("a rename that would break the name rules fails to apply")
    {
        Fixture f;
        f.perform(renameEdit(score, "Score", "Points"));
        f.undo();
        // Best took the name since: renaming Score to it again (a redo) would give two siblings one name
        f.perform(renameEdit(best, "Best", "Points"));
        const ControlRenameEdit clash = renameEdit(score, "Score", "Points");
        const auto applied = applyEdit(f.edits, clash, EditSide::New);
        REQUIRE_FALSE(applied.has_value());
        CHECK(applied.error().code == ErrorCode::InvalidName);
        CHECK(nameOf(f.document(), score) == "Score");
    }

    TEST_CASE("refuses a document that is not open, a missing control and an unknown field")
    {
        Fixture f;
        auto edit = textEdit("0", "10");
        edit.document = pause;
        CHECK(applyEdit(f.edits, edit, EditSide::New).error().code == ErrorCode::MissingDocument);

        edit = textEdit("0", "10");
        edit.control = ControlId{ 77 };
        CHECK(applyEdit(f.edits, edit, EditSide::New).error().code == ErrorCode::MissingControl);

        edit = textEdit("0", "10");
        edit.field = "colour";
        CHECK(applyEdit(f.edits, edit, EditSide::New).error().code == ErrorCode::UnknownField);

        const EditWorld noDocuments{ .types = f.types, .registry = f.world.registry() };
        CHECK(applyEdit(noDocuments, textEdit("0", "10"), EditSide::New).error().code == ErrorCode::MissingDocument);
        CHECK_FALSE(f.document().dirty(f.types));
    }

    TEST_CASE("titles a control edit by the names it recorded")
    {
        World world;
        CHECK(editTitle(textEdit("0", "10"), world.registry()) == "Edit Label.text 'Score'");
        CHECK(editTitle(renameEdit(score, "Score", "Points"), world.registry()) == "Rename 'Score'");
        CHECK(aegis::editor::describe(Edit{ textEdit("0", "10") }) == "the edit of Label.text in 'hud.ui'");
        CHECK(aegis::editor::describe(Edit{ renameEdit(score, "Score", "Points") }) == "renaming 'Score' to 'Points' in 'hud.ui'");
    }

    TEST_CASE("an edit that changes nothing is not recorded")
    {
        Fixture f;
        f.history.record(textEdit("0", "0"));
        f.history.record(renameEdit(score, "Score", "Score"));
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::checkControlName")
{
    TEST_CASE("refuses an empty name, a slash and a sibling's name")
    {
        const auto types = controlTypes();
        const auto document = openHud(types);
        const auto& control = *document.tree().find(score);
        CHECK(checkControlName(control, "Points").has_value());
        CHECK(checkControlName(control, "Score").has_value());
        CHECK(checkControlName(control, "").error().code == ErrorCode::InvalidName);
        CHECK(checkControlName(control, "Hud/Points").error().code == ErrorCode::InvalidName);
        CHECK(checkControlName(control, "Best").error().code == ErrorCode::InvalidName);
        // A name used elsewhere in the tree is no sibling's
        CHECK(checkControlName(control, "Hud").has_value());
        CHECK(checkControlName(*document.tree().find(root), "Anything").has_value());
    }
}

TEST_SUITE("editor::ControlSelection")
{
    TEST_CASE("selects, adds, toggles and keeps the active control last")
    {
        ControlSelection selection;
        CHECK(selection.empty());
        CHECK_FALSE(selection.active());

        selection.select(hud, score);
        selection.add(hud, best);
        selection.add(hud, score);
        CHECK(std::ranges::equal(selection.controls(), std::array{ best, score }));
        CHECK(selection.active() == score);

        selection.toggle(hud, score);
        CHECK(selection.active() == best);
        selection.toggle(hud, hudRow);
        CHECK(selection.contains(hud, hudRow));
        CHECK_FALSE(selection.contains(pause, hudRow));

        selection.remove(pause, best);
        CHECK(selection.contains(hud, best));
        selection.remove(hud, best);
        CHECK_FALSE(selection.contains(hud, best));

        selection.assign(hud, std::array{ score, best, score });
        CHECK(std::ranges::equal(selection.controls(), std::array{ best, score }));
        selection.clear();
        CHECK(selection.empty());
        CHECK(selection.document() == 0);
    }

    TEST_CASE("selecting in another document starts a new selection")
    {
        ControlSelection selection;
        selection.select(hud, score);
        selection.add(hud, best);
        selection.add(pause, score);
        CHECK(selection.document() == pause);
        CHECK(std::ranges::equal(selection.controls(), std::array{ score }));
        selection.toggle(hud, best);
        CHECK(selection.document() == hud);
        CHECK(std::ranges::equal(selection.controls(), std::array{ best }));
    }

    TEST_CASE("prune drops a control that is no longer in the tree")
    {
        const auto types = controlTypes();
        auto document = openHud(types);
        ControlSelection selection;
        selection.assign(hud, std::array{ score, best, ControlId{ 77 } });
        auto* row = document.tree().find(hudRow);
        REQUIRE(row);
        const auto removed = row->removeChild(*document.tree().find(best));
        REQUIRE(removed);
        selection.prune(document.tree());
        CHECK(std::ranges::equal(selection.controls(), std::array{ score }));
    }
}

TEST_SUITE("editor::EditedUiDocument publishing")
{
    TEST_CASE("is unpublished after a change or a revert, and published once marked or reloaded")
    {
        Fixture f;
        CHECK_FALSE(f.document().unpublished());

        f.perform(textEdit("0", "10"));
        CHECK(f.document().unpublished());
        const auto captured = f.document().capture(f.types);
        REQUIRE(captured.has_value());
        f.document().markPublished();
        CHECK_FALSE(f.document().unpublished());
        // The published object stays as it is: the next change captures a new one
        f.perform(textEdit("10", "20"));
        const auto again = f.document().capture(f.types);
        REQUIRE(again.has_value());
        CHECK(*again != *captured);
        CHECK(*f.document().capture(f.types) == *again);
        f.document().markPublished();

        REQUIRE(f.document().revert(f.types) == true);
        CHECK(f.document().unpublished());
        f.document().markPublished();
        f.perform(textEdit("0", "30"));
        REQUIRE(f.document().reload(parse(hudText, f.types), f.types).has_value());
        CHECK_FALSE(f.document().unpublished());
    }

    TEST_CASE("the capture is the document the text is written from")
    {
        Fixture f;
        f.perform(textEdit("0", "10"));
        const auto captured = f.document().capture(f.types);
        REQUIRE(captured.has_value());
        CHECK(f.document().text(f.types) == aegis::serialize::writeUiDocument(**captured).value());
        CHECK((*captured)->id == hud);
    }

    TEST_CASE("the context's unsaved changes include a dirty UI document once it has the types")
    {
        const auto types = controlTypes();
        World world;
        aegis::editor::EditorContext context;
        context.setWorld(world);
        REQUIRE(context.uiDocuments().open(hud, "ui/hud.ui", parse(hudText, types), types).has_value());
        auto* label = dynamic_cast<Label*>(context.uiDocuments().find(hud)->tree().find(score));
        REQUIRE(label);
        label->setText("10");
        context.uiDocuments().find(hud)->markChanged();

        CHECK_FALSE(context.unsaved()); // No types to compare with
        context.setTypes(types);
        CHECK(context.uiDocumentsUnsaved());
        CHECK(context.unsaved());
        CHECK_FALSE(context.sceneUnsaved());
    }

    TEST_CASE("a control edited before play and deleted during it is brought back after Stop, and then its edit undone")
    {
        const auto types = controlTypes();
        World world;
        World play;
        aegis::editor::EditorContext context;
        context.setTypes(types);
        context.setWorld(world);
        REQUIRE(context.uiDocuments().open(hud, "ui/hud.ui", parse(hudText, types), types).has_value());
        const auto& document = *context.uiDocuments().find(hud);
        REQUIRE(editControlFields(context.edits(), context.undoStack(), hud, std::array{ score }, "text", Value{ std::string{ "10" } }, VectorElements::All).has_value());

        context.enterPlay(play);
        REQUIRE(deleteControls(context.edits(), context.undoStack(), hud, std::array{ score }).has_value());
        context.exitPlay();
        CHECK_FALSE(document.tree().find(score));

        REQUIRE(applyEdits(context.edits(), context.undoStack().undo(), EditSide::Old).empty());
        CHECK(labelText(document, score) == "10");
        REQUIRE(applyEdits(context.edits(), context.undoStack().undo(), EditSide::Old).empty());
        CHECK(labelText(document, score) == "0");
        CHECK_FALSE(context.undoStack().canUndo());
    }
}

TEST_SUITE("editor::editControlFields")
{
    TEST_CASE("edits one control through its own type, undoably")
    {
        Fixture f;
        REQUIRE(editControlFields(f.edits, f.history, hud, std::array{ score }, "text", Value{ std::string{ "10" } }, VectorElements::All).has_value());
        CHECK(labelText(f.document(), score) == "10");
        CHECK(f.document().unpublished());
        CHECK(editTitle(f.history.nextUndo().front(), f.world.registry()) == "Edit Label.text 'Score'");
        f.undo();
        CHECK(labelText(f.document(), score) == "0");
    }

    TEST_CASE("edits a field of controls of several types as one entry")
    {
        Fixture f;
        // A Label and a plain Control share Control's fields
        REQUIRE(editControlFields(f.edits, f.history, hud, std::array{ score, hudRow }, "visible", Value{ false }, VectorElements::All).has_value());
        CHECK_FALSE(f.document().tree().find(score)->visible());
        CHECK_FALSE(f.document().tree().find(hudRow)->visible());
        CHECK(f.history.nextUndo().size() == 2);
        CHECK(f.history.nextUndoTitle() == "Edit visible on 2 controls");

        f.undo();
        CHECK(f.document().tree().find(score)->visible());
        CHECK(f.document().tree().find(hudRow)->visible());
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("a drag over several controls is one entry")
    {
        Fixture f;
        for (const auto* text : { "1", "2", "3" })
            REQUIRE(editControlFields(f.edits, f.history, hud, std::array{ score, best }, "text", Value{ std::string{ text } }, VectorElements::All, true).has_value());
        f.history.seal();
        CHECK(labelText(f.document(), best) == "3");
        f.undo();
        CHECK(labelText(f.document(), score) == "0");
        CHECK(labelText(f.document(), best) == "99");
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("refuses a field the control's type lacks, a missing control and a document that is not open")
    {
        Fixture f;
        CHECK(editControlFields(f.edits, f.history, hud, std::array{ hudRow }, "text", Value{ std::string{ "10" } }, VectorElements::All).error().code == ErrorCode::UnknownField);
        CHECK(editControlFields(f.edits, f.history, pause, std::array{ score }, "text", Value{ std::string{ "10" } }, VectorElements::All).error().code == ErrorCode::MissingDocument);
        CHECK(editControlFields(f.edits, f.history, hud, std::array{ ControlId{ 77 } }, "visible", Value{ false }, VectorElements::All).error().code == ErrorCode::MissingControl);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("writes the edited element of a vector to every control, also one the active control already has")
    {
        Fixture f;
        f.document().tree().find(score)->setCustomMinimumSize({ 0.0f, 2.0f });
        f.document().tree().find(best)->setCustomMinimumSize({ 5.0f, 4.0f });

        // x of the first control's size was set to 0, its own x: y is each control's own
        REQUIRE(editControlFields(f.edits, f.history, hud, std::array{ score, best }, "customMinimumSize", Value{ aegis::math::Float2{ 0.0f, 2.0f } }, VectorElements::X).has_value());
        CHECK(f.document().tree().find(score)->customMinimumSize() == aegis::math::Float2{ 0.0f, 2.0f });
        CHECK(f.document().tree().find(best)->customMinimumSize() == aegis::math::Float2{ 0.0f, 4.0f });
        CHECK(f.history.nextUndoTitle() == "Edit customMinimumSize on 2 controls");

        f.undo();
        CHECK(f.document().tree().find(best)->customMinimumSize() == aegis::math::Float2{ 5.0f, 4.0f });
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::renameControl")
{
    TEST_CASE("renames a control undoably, and typing merges")
    {
        Fixture f;
        REQUIRE(renameControl(f.edits, f.history, hud, score, "P", true).has_value());
        REQUIRE(renameControl(f.edits, f.history, hud, score, "Points", true).has_value());
        f.history.seal();
        CHECK(nameOf(f.document(), score) == "Points");
        f.undo();
        CHECK(nameOf(f.document(), score) == "Score");
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("refuses a name checkControlName refuses, recording nothing")
    {
        Fixture f;
        const auto taken = renameControl(f.edits, f.history, hud, score, "Best");
        REQUIRE_FALSE(taken.has_value());
        CHECK(taken.error().code == ErrorCode::InvalidName);
        CHECK(renameControl(f.edits, f.history, hud, score, "").error().code == ErrorCode::InvalidName);
        CHECK(nameOf(f.document(), score) == "Score");
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::newUiDocument")
{
    TEST_CASE("numbers the path while it is taken")
    {
        const std::set<std::string, std::less<>> taken{ "ui/New UI Document.ui", "ui/New UI Document 2.ui" };
        const auto isTaken = [&taken](std::string_view path) { return taken.contains(path); };
        CHECK(newUiDocumentPath("ui", isTaken) == "ui/New UI Document 3.ui");
        CHECK(newUiDocumentPath("", isTaken) == "New UI Document.ui");
    }

    TEST_CASE("writes a root Control named Root over the whole canvas, which reads back")
    {
        const auto types = controlTypes();
        const auto text = newUiDocumentText(hud, types);
        REQUIRE(text.has_value());
        const auto document = parse(*text, types);
        CHECK(document.id == hud);
        auto tree = aegis::serialize::instantiate(document, types);
        REQUIRE(tree.has_value());
        const auto& root = tree->root();
        CHECK(root.name() == "Root");
        CHECK(root.id().isValid());
        CHECK(root.children().empty());
        aegis::ui::Control fullRect;
        fullRect.setAnchors(aegis::ui::AnchorPreset::FullRect);
        CHECK(root.anchors() == fullRect.anchors());

        // A new document opens clean
        const auto opened = EditedUiDocument::create(hud, "New UI Document.ui", document, types);
        REQUIRE(opened.has_value());
        CHECK_FALSE(opened->dirty(types));
    }
}

namespace
{
// The names of the children of 'parent', in order
auto childNames(const EditedUiDocument& document, ControlId parent) -> std::vector<std::string>
{
    const auto* control = document.tree().find(parent);
    REQUIRE(control);
    std::vector<std::string> names;
    for (const auto& child : control->children())
        names.push_back(child->name());
    return names;
}

// The control IDs of 'control' and its subtree
void collectIds(const Control& control, std::vector<std::uint64_t>& ids)
{
    ids.push_back(control.id().value);
    for (const auto& child : control.children())
        collectIds(*child, ids);
}

void collectIds(const aegis::serialize::UiControl& control, std::vector<std::uint64_t>& ids)
{
    ids.push_back(control.id);
    for (const auto& child : control.children)
        collectIds(child, ids);
}

auto names(std::initializer_list<std::string_view> list) -> std::vector<std::string>
{
    return { list.begin(), list.end() };
}
}

TEST_SUITE("editor::ControlSubtreeEdit")
{
    TEST_CASE("an added control applies, undoes and redoes")
    {
        Fixture f;
        const auto edit = newControlEdit(f.types, f.document(), "Label", hudRow, 1);
        REQUIRE(edit.has_value());
        CHECK(edit->subtree.name == "Label");
        CHECK(edit->subtree.id != 0);
        CHECK(editTitle(*edit, f.world.registry()) == "Add Label 'Label'");

        const ControlId added{ edit->subtree.id };
        f.perform(*edit);
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Label", "Best" }));
        CHECK(dynamic_cast<const Label*>(f.document().tree().find(added)));
        CHECK(f.document().dirty(f.types));

        f.undo();
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
        CHECK_FALSE(f.document().tree().find(added));
        CHECK_FALSE(f.document().dirty(f.types));

        f.redo();
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Label", "Best" }));
        CHECK(f.document().tree().find(added));
    }

    TEST_CASE("a new control of a taken name is numbered, and an unknown type or parent is refused")
    {
        Fixture f;
        const auto first = newControlEdit(f.types, f.document(), "Label", hudRow, 0);
        REQUIRE(first.has_value());
        f.perform(*first);
        const auto second = newControlEdit(f.types, f.document(), "Label", hudRow, 0);
        REQUIRE(second.has_value());
        CHECK(second->subtree.name == "Label 2");
        CHECK(second->subtree.id != first->subtree.id);

        const auto unknown = newControlEdit(f.types, f.document(), "Lamp", hudRow, 0);
        REQUIRE_FALSE(unknown.has_value());
        CHECK(unknown.error().code == ErrorCode::UiFailed);
        const auto missing = newControlEdit(f.types, f.document(), "Label", ControlId{ 77 }, 0);
        REQUIRE_FALSE(missing.has_value());
        CHECK(missing.error().code == ErrorCode::MissingControl);
    }

    TEST_CASE("an added control whose ID is zero or one the document has already fails to apply")
    {
        Fixture f;
        const auto edit = newControlEdit(f.types, f.document(), "Label", aegis::ui::ControlId{ root }, 0);
        REQUIRE(edit.has_value());
        f.perform(*edit);
        const auto again = applyEdit(f.edits, *edit, EditSide::New);
        REQUIRE_FALSE(again.has_value());
        CHECK(again.error().code == ErrorCode::TakenControlId);

        auto zero = newControlEdit(f.types, f.document(), "Label", hudRow, 0);
        REQUIRE(zero.has_value());
        zero->subtree.id = 0;
        const auto refused = applyEdit(f.edits, *zero, EditSide::New);
        REQUIRE_FALSE(refused.has_value());
        CHECK(refused.error().code == ErrorCode::TakenControlId);
    }

    TEST_CASE("a delete undoes to the same IDs and names")
    {
        Fixture f;
        const auto edit = deleteControlEdit(f.types, f.document(), hudRow);
        REQUIRE(edit.has_value());
        CHECK(edit->remove);
        CHECK(edit->parent == root);
        CHECK(edit->index == 0);
        CHECK(editTitle(*edit, f.world.registry()) == "Delete 'Hud'");

        f.perform(*edit);
        CHECK(childNames(f.document(), root).empty());
        CHECK_FALSE(f.document().tree().find(score));

        f.undo();
        CHECK(childNames(f.document(), root) == names({ "Hud" }));
        CHECK(nameOf(f.document(), hudRow) == "Hud");
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
        CHECK(labelText(f.document(), score) == "0");
        CHECK(labelText(f.document(), best) == "99");
        CHECK_FALSE(f.document().dirty(f.types));

        f.redo();
        CHECK_FALSE(f.document().tree().find(hudRow));
    }

    TEST_CASE("a duplicate's subtree has only new IDs and its root a unique name")
    {
        Fixture f;
        const auto edit = duplicateControlEdit(f.types, f.document(), hudRow);
        REQUIRE(edit.has_value());
        CHECK(edit->subtree.name == "Hud 2");
        CHECK(edit->parent == root);
        CHECK(edit->index == 1);
        CHECK(editTitle(*edit, f.world.registry()) == "Duplicate 'Hud'");

        std::vector<std::uint64_t> original;
        collectIds(f.document().tree().root(), original);
        std::vector<std::uint64_t> copied;
        collectIds(edit->subtree, copied);
        REQUIRE(copied.size() == 3);
        for (const auto id : copied)
        {
            CHECK(id != 0);
            CHECK_FALSE(std::ranges::contains(original, id));
        }
        std::ranges::sort(copied);
        CHECK(std::ranges::adjacent_find(copied) == copied.end());

        f.perform(*edit);
        CHECK(childNames(f.document(), root) == names({ "Hud", "Hud 2" }));
        const ControlId copy{ edit->subtree.id };
        CHECK(childNames(f.document(), copy) == names({ "Score", "Best" }));
        CHECK(labelText(f.document(), ControlId{ edit->subtree.children.front().id }) == "0");
        CHECK(f.document().capture(f.types).has_value());

        f.undo();
        CHECK(childNames(f.document(), root) == names({ "Hud" }));
        CHECK_FALSE(f.document().dirty(f.types));
        f.redo();
        CHECK(childNames(f.document(), root) == names({ "Hud", "Hud 2" }));
    }

    TEST_CASE("a duplicate of several controls keeps their order and undoes as one entry")
    {
        Fixture f;
        ControlSelection selection;
        selection.assign(hud, std::array{ best, score });
        {
            aegis::editor::UndoGroup group{ f.history, "Duplicate 2 controls" };
            for (const auto control : selectedRoots(f.document().tree(), selection))
            {
                const auto edit = duplicateControlEdit(f.types, f.document(), control);
                REQUIRE(edit.has_value());
                f.perform(*edit);
            }
        }
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Score 2", "Best", "Best 2" }));
        f.undo();
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
    }

    TEST_CASE("a duplicate goes right after its control and counts past the copies")
    {
        Fixture f;
        const auto first = duplicateControlEdit(f.types, f.document(), score);
        REQUIRE(first.has_value());
        f.perform(*first);
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Score 2", "Best" }));

        const auto second = duplicateControlEdit(f.types, f.document(), ControlId{ first->subtree.id });
        REQUIRE(second.has_value());
        f.perform(*second);
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Score 2", "Score 3", "Best" }));
    }
}

TEST_SUITE("editor::ControlMoveEdit")
{
    TEST_CASE("a reparent applies, undoes and redoes with each side's offsets")
    {
        Fixture f;
        const aegis::ui::Sides offsets{ .left = 1.0f, .top = 2.0f, .right = 3.0f, .bottom = 4.0f };
        const auto edit = moveControlEdit(f.document(), best, root, 0, offsets);
        REQUIRE(edit.has_value());
        CHECK(edit->oldParent == hudRow);
        CHECK(edit->oldIndex == 1);
        CHECK(edit->oldOffsets == aegis::ui::Sides{});
        CHECK(editTitle(*edit, f.world.registry()) == "Move 'Best'");

        f.perform(*edit);
        CHECK(childNames(f.document(), root) == names({ "Best", "Hud" }));
        CHECK(childNames(f.document(), hudRow) == names({ "Score" }));
        CHECK(f.document().tree().find(best)->offsets() == offsets);

        f.undo();
        CHECK(childNames(f.document(), root) == names({ "Hud" }));
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
        CHECK(f.document().tree().find(best)->offsets() == aegis::ui::Sides{});
        CHECK_FALSE(f.document().dirty(f.types));

        f.redo();
        CHECK(childNames(f.document(), root) == names({ "Best", "Hud" }));
        CHECK(f.document().tree().find(best)->offsets() == offsets);
    }

    TEST_CASE("a reorder among the siblings undoes to the old place")
    {
        Fixture f;
        const auto edit = moveControlEdit(f.document(), best, hudRow, 0, {});
        REQUIRE(edit.has_value());
        f.perform(*edit);
        CHECK(childNames(f.document(), hudRow) == names({ "Best", "Score" }));
        f.undo();
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
    }

    TEST_CASE("a move into the control's own subtree or next to a sibling of its name fails to apply")
    {
        Fixture f;
        const auto intoItself = moveControlEdit(f.document(), hudRow, score, 0, {});
        REQUIRE(intoItself.has_value());
        const auto refused = applyEdit(f.edits, *intoItself, EditSide::New);
        REQUIRE_FALSE(refused.has_value());
        CHECK(refused.error().code == ErrorCode::UiFailed);

        // Best moves up and takes the name "Score", which its new siblings don't have
        const auto up = moveControlEdit(f.document(), best, root, 1, {});
        REQUIRE(up.has_value());
        f.perform(*up);
        f.perform(renameEdit(best, "Best", "Score"));
        const auto clash = moveControlEdit(f.document(), score, root, 0, {});
        REQUIRE(clash.has_value());
        const auto named = applyEdit(f.edits, *clash, EditSide::New);
        REQUIRE_FALSE(named.has_value());
        CHECK(named.error().code == ErrorCode::InvalidName);
        CHECK(childNames(f.document(), hudRow) == names({ "Score" }));
    }
}

TEST_SUITE("editor::control structure edits of the root")
{
    TEST_CASE("the root's delete, duplicate and move fail")
    {
        Fixture f;
        const auto deleted = deleteControlEdit(f.types, f.document(), root);
        REQUIRE_FALSE(deleted.has_value());
        CHECK(deleted.error().code == ErrorCode::RootControl);
        const auto duplicated = duplicateControlEdit(f.types, f.document(), root);
        REQUIRE_FALSE(duplicated.has_value());
        CHECK(duplicated.error().code == ErrorCode::RootControl);
        const auto moved = moveControlEdit(f.document(), root, hudRow, 0, {});
        REQUIRE_FALSE(moved.has_value());
        CHECK(moved.error().code == ErrorCode::RootControl);

        // Edits made by hand fail to apply as well
        auto subtree = aegis::serialize::saveControl(f.document().tree().root(), f.types);
        REQUIRE(subtree.has_value());
        const ControlSubtreeEdit deleteRoot{ .document = hud, .file = "hud.ui", .subtree = std::move(*subtree), .remove = true };
        const auto deleteApplied = applyEdit(f.edits, deleteRoot, EditSide::New);
        REQUIRE_FALSE(deleteApplied.has_value());
        CHECK(deleteApplied.error().code == ErrorCode::RootControl);

        const ControlMoveEdit moveRoot{ .document = hud, .file = "hud.ui", .control = root, .name = "Root", .oldParent = root, .newParent = hudRow };
        const auto moveApplied = applyEdit(f.edits, moveRoot, EditSide::New);
        REQUIRE_FALSE(moveApplied.has_value());
        CHECK(moveApplied.error().code == ErrorCode::RootControl);
        CHECK(childNames(f.document(), root) == names({ "Hud" }));
    }
}

TEST_SUITE("editor::control structure helpers")
{
    TEST_CASE("selectedRoots drops a selected child of a selected parent and returns tree order")
    {
        const auto types = controlTypes();
        const auto document = openHud(types);
        ControlSelection selection;
        selection.assign(hud, std::array{ best, score });
        CHECK(selectedRoots(document.tree(), selection) == std::vector{ score, best });

        selection.assign(hud, std::array{ best, hudRow, ControlId{ 77 }, score });
        CHECK(selectedRoots(document.tree(), selection) == std::vector{ hudRow });

        selection.clear();
        CHECK(selectedRoots(document.tree(), selection).empty());
    }

    TEST_CASE("uniqueChildName counts past existing numbers")
    {
        Control parent;
        CHECK(uniqueChildName(parent, "Button") == "Button");
        parent.emplaceChild<Control>().setName("Button");
        CHECK(uniqueChildName(parent, "Button") == "Button 2");
        parent.emplaceChild<Control>().setName("Button 2");
        CHECK(uniqueChildName(parent, "Button") == "Button 3");
        CHECK(uniqueChildName(parent, "Button 2") == "Button 3");
        CHECK(uniqueChildName(parent, "Button 12") == "Button 3");
        CHECK(uniqueChildName(parent, "Label") == "Label");
        // Only a number after a space is one
        CHECK(uniqueChildName(parent, "Button2") == "Button2");
        CHECK(uniqueChildName(parent, "2") == "2");
    }

    TEST_CASE("newControlId is never zero nor taken")
    {
        const auto types = controlTypes();
        const auto document = openHud(types);
        for (int i = 0; i < 100; ++i)
        {
            const auto id = newControlId(document.tree());
            CHECK(id.isValid());
            CHECK_FALSE(document.tree().find(id));
        }
    }

    TEST_CASE("a control laid out with offsetsKeepingRect's offsets gets back its rectangle for every anchor preset")
    {
        using aegis::ui::AnchorPreset;
        constexpr std::array presets{
            AnchorPreset::TopLeft,
            AnchorPreset::TopRight,
            AnchorPreset::BottomLeft,
            AnchorPreset::BottomRight,
            AnchorPreset::Center,
            AnchorPreset::TopWide,
            AnchorPreset::BottomWide,
            AnchorPreset::LeftWide,
            AnchorPreset::RightWide,
            AnchorPreset::FullRect,
        };
        for (const float scale : { 1.0f, 2.0f })
        {
            for (const auto preset : presets)
            {
                CAPTURE(scale);
                CAPTURE(static_cast<int>(preset));
                aegis::ui::ControlTree tree{ aegis::ui::ScaleSettings{ .mode = aegis::ui::ScaleMode::Dpi } };
                // A parent away from the target's corner, so its position counts
                auto& panel = tree.root().emplaceChild<Control>();
                panel.setOffsets({ .left = 50.0f, .top = 40.0f, .right = 450.0f, .bottom = 340.0f });
                auto& child = panel.emplaceChild<Control>();
                child.setAnchors(preset);
                child.setCustomMinimumSize({ 20.0f, 10.0f });
                constexpr aegis::math::Float2 target{ 1000.0f, 800.0f };
                tree.layout(target * scale, scale);
                REQUIRE(tree.scale() == scale);

                // At least the minimum size in pixels, which layout grows a control to
                const aegis::ui::Rect rect{ .position = { 130.0f * scale, 95.0f * scale }, .size = { 64.0f * scale, 30.0f * scale } };
                child.setOffsets(offsetsKeepingRect(child.anchors(), rect, panel.rect(), tree.scale()));
                tree.layout(target * scale, scale);
                CHECK(child.rect().position.x == doctest::Approx(rect.position.x));
                CHECK(child.rect().position.y == doctest::Approx(rect.position.y));
                CHECK(child.rect().size.x == doctest::Approx(rect.size.x));
                CHECK(child.rect().size.y == doctest::Approx(rect.size.y));
            }
        }
    }
}

TEST_SUITE("editor::creatableControls")
{
    TEST_CASE("lists the registered controls that can be created, sorted by name")
    {
        const auto types = controlTypes();
        const auto controls = aegis::editor::creatableControls(types);
        std::vector<std::string> listed;
        for (const auto* type : controls)
        {
            CHECK(type->category == aegis::reflect::TypeCategory::Control);
            CHECK(type->attachment<aegis::ui::ControlFactory>());
            listed.push_back(type->name);
        }
        CHECK(std::ranges::is_sorted(listed));
        for (const auto* name : { "Button", "Column", "Control", "Label" })
            CHECK(std::ranges::contains(listed, std::string{ name }));
    }
}

TEST_SUITE("editor::control structure commands")
{
    using aegis::editor::addControl;
    using aegis::editor::checkControlDrop;
    using aegis::editor::ControlDrop;
    using aegis::editor::deleteControls;
    using aegis::editor::duplicateControls;
    using aegis::editor::moveControls;

    TEST_CASE("addControl adds the type last under the parent as one entry")
    {
        Fixture f;
        const auto added = addControl(f.edits, f.history, hud, "Button", hudRow);
        REQUIRE(added.has_value());
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best", "Button" }));
        CHECK(f.history.nextUndo().size() == 1);
        f.undo();
        CHECK_FALSE(f.document().tree().find(*added));
        CHECK_FALSE(f.history.canUndo());

        CHECK(addControl(f.edits, f.history, hud, "Nothing", hudRow).error().code == ErrorCode::UiFailed);
        CHECK(addControl(f.edits, f.history, hud, "Label", ControlId{ 77 }).error().code == ErrorCode::MissingControl);
        CHECK(addControl(f.edits, f.history, pause, "Label", root).error().code == ErrorCode::MissingDocument);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("deleteControls deletes several as one entry and undoes to the same places")
    {
        Fixture f;
        REQUIRE(deleteControls(f.edits, f.history, hud, std::array{ score, best }).has_value());
        CHECK(childNames(f.document(), hudRow).empty());
        CHECK(f.history.nextUndoTitle() == "Delete 2 controls");
        f.undo();
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
        CHECK_FALSE(f.history.canUndo());

        CHECK(deleteControls(f.edits, f.history, hud, std::array{ root }).error().code == ErrorCode::RootControl);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("duplicateControls returns the copies in order")
    {
        Fixture f;
        const auto copies = duplicateControls(f.edits, f.history, hud, std::array{ score, best });
        REQUIRE(copies.has_value());
        REQUIRE(copies->size() == 2);
        CHECK(nameOf(f.document(), copies->at(0)) == "Score 2");
        CHECK(nameOf(f.document(), copies->at(1)) == "Best 2");
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Score 2", "Best", "Best 2" }));
        CHECK(f.history.nextUndoTitle() == "Duplicate 2 controls");
        f.undo();
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
    }

    TEST_CASE("a drop on a row's upper edge, lower edge or middle places the controls before, after or into it")
    {
        Fixture f;
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ best }, score, ControlDrop::Before).has_value());
        CHECK(childNames(f.document(), hudRow) == names({ "Best", "Score" }));
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ best }, score, ControlDrop::After).has_value());
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ score }, root, ControlDrop::Into).has_value());
        CHECK(childNames(f.document(), root) == names({ "Hud", "Score" }));
        CHECK(childNames(f.document(), hudRow) == names({ "Best" }));
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ score }, hudRow, ControlDrop::Before).has_value());
        CHECK(childNames(f.document(), root) == names({ "Score", "Hud" }));

        // Each one undoes on its own
        f.undo();
        CHECK(childNames(f.document(), root) == names({ "Hud", "Score" }));
        f.undo();
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
        f.undo();
        CHECK(childNames(f.document(), hudRow) == names({ "Best", "Score" }));
        f.undo();
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("a drop after a sibling in the middle counts the places without the dragged control")
    {
        Fixture f;
        REQUIRE(addControl(f.edits, f.history, hud, "Label", hudRow).has_value());
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ score }, best, ControlDrop::After).has_value());
        CHECK(childNames(f.document(), hudRow) == names({ "Best", "Score", "Label" }));
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ score }, best, ControlDrop::Before).has_value());
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best", "Label" }));
    }

    TEST_CASE("several dragged controls keep their tree order and move as one entry")
    {
        Fixture f;
        const auto label = addControl(f.edits, f.history, hud, "Label", hudRow);
        REQUIRE(label.has_value());
        // Hud: Score, Best, Label; Score and Label go after Best
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ score, *label }, best, ControlDrop::After).has_value());
        CHECK(childNames(f.document(), hudRow) == names({ "Best", "Score", "Label" }));
        CHECK(f.history.nextUndoTitle() == "Move 2 controls");
        // Before Best: the first goes there, the next after it
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ score, *label }, best, ControlDrop::Before).has_value());
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Label", "Best" }));
        // Into the root, last, in order
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ score, *label }, root, ControlDrop::Into).has_value());
        CHECK(childNames(f.document(), root) == names({ "Hud", "Score", "Label" }));

        f.undo();
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Label", "Best" }));
        f.redo();
        CHECK(childNames(f.document(), root) == names({ "Hud", "Score", "Label" }));
    }

    TEST_CASE("a reparent takes the offsets that keep the rectangle and a reorder keeps its own")
    {
        Fixture f;
        const aegis::ui::Sides kept{ .left = 5.0f, .top = 6.0f, .right = 7.0f, .bottom = 8.0f };
        int asked = 0;
        const auto keepRect = [&](const Control& control, const Control& newParent) -> std::optional<aegis::ui::Sides> {
            ++asked;
            CHECK(control.id() == best);
            CHECK(newParent.id() == root);
            return kept;
        };
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ best }, hudRow, ControlDrop::After, keepRect).has_value());
        CHECK(asked == 1);
        CHECK(f.document().tree().find(best)->offsets() == kept);

        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ best }, hudRow, ControlDrop::Before, keepRect).has_value());
        CHECK(asked == 1);
        CHECK(childNames(f.document(), root) == names({ "Best", "Hud" }));
        CHECK(f.document().tree().find(best)->offsets() == kept);

        // Without a canvas the offsets stay
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ best }, hudRow, ControlDrop::Into).has_value());
        CHECK(f.document().tree().find(best)->offsets() == kept);
        f.undo();
        f.undo();
        f.undo();
        CHECK(f.document().tree().find(best)->offsets() == aegis::ui::Sides{});
        CHECK_FALSE(f.document().dirty(f.types));
    }

    TEST_CASE("a drop where the controls already are records nothing")
    {
        Fixture f;
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ score }, best, ControlDrop::Before).has_value());
        REQUIRE(moveControls(f.edits, f.history, hud, std::array{ best }, hudRow, ControlDrop::Into).has_value());
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("refuses the root, a drop beside the root, into a dragged control and a name the new siblings share")
    {
        Fixture f;
        const auto& tree = f.document().tree();
        CHECK(checkControlDrop(tree, std::array{ score }, hudRow, ControlDrop::Into).value() == hudRow);
        CHECK(checkControlDrop(tree, std::array{ score }, best, ControlDrop::After).value() == hudRow);
        CHECK(checkControlDrop(tree, std::array{ root }, hudRow, ControlDrop::Into).error().code == ErrorCode::RootControl);
        CHECK(checkControlDrop(tree, std::array{ score }, root, ControlDrop::Before).error().code == ErrorCode::RootControl);
        CHECK(checkControlDrop(tree, std::array{ score }, root, ControlDrop::After).error().code == ErrorCode::RootControl);
        CHECK(checkControlDrop(tree, std::array{ score }, score, ControlDrop::Before).error().code == ErrorCode::UiFailed);
        CHECK(checkControlDrop(tree, std::array{ hudRow }, best, ControlDrop::Into).error().code == ErrorCode::UiFailed);
        CHECK(checkControlDrop(tree, std::array{ score }, ControlId{ 77 }, ControlDrop::Into).error().code == ErrorCode::MissingControl);

        // A child of the root named "Score": Score can't join it, and neither can two controls named alike
        const auto label = addControl(f.edits, f.history, hud, "Label", root);
        REQUIRE(label.has_value());
        REQUIRE(aegis::editor::renameControl(f.edits, f.history, hud, *label, "Score").has_value());
        CHECK(checkControlDrop(tree, std::array{ score }, root, ControlDrop::Into).error().code == ErrorCode::InvalidName);
        CHECK(checkControlDrop(tree, std::array{ score }, hudRow, ControlDrop::After).error().code == ErrorCode::InvalidName);
        CHECK(checkControlDrop(tree, std::array{ score, *label }, best, ControlDrop::Into).error().code == ErrorCode::InvalidName);
        // Into the parent it is in already, a control keeps its name
        CHECK(checkControlDrop(tree, std::array{ score }, hudRow, ControlDrop::Into).has_value());

        const auto refused = moveControls(f.edits, f.history, hud, std::array{ score }, root, ControlDrop::Into);
        REQUIRE_FALSE(refused.has_value());
        CHECK(refused.error().code == ErrorCode::InvalidName);
        CHECK(childNames(f.document(), hudRow) == names({ "Score", "Best" }));
        CHECK(std::holds_alternative<ControlRenameEdit>(f.history.nextUndo().front())); // Nothing recorded after the rename
    }
}

TEST_SUITE("editor::control drops")
{
    TEST_CASE("the upper and lower quarters of a row drop before and after it and the middle into it")
    {
        using aegis::editor::ControlDrop;
        using aegis::editor::controlDropAt;
        CHECK(controlDropAt(0.0f) == ControlDrop::Before);
        CHECK(controlDropAt(0.24f) == ControlDrop::Before);
        CHECK(controlDropAt(0.25f) == ControlDrop::Into);
        CHECK(controlDropAt(0.5f) == ControlDrop::Into);
        CHECK(controlDropAt(0.75f) == ControlDrop::Into);
        CHECK(controlDropAt(0.76f) == ControlDrop::After);
        CHECK(controlDropAt(1.0f) == ControlDrop::After);
    }

    TEST_CASE("a selected root leaves the other selected controls to act on")
    {
        const auto types = controlTypes();
        const auto document = openHud(types);
        ControlSelection selection;
        selection.assign(hud, std::array{ root, best, score });
        CHECK(aegis::editor::selectedRootsBelowRoot(document.tree(), selection) == std::vector{ score, best });
        CHECK(selection.controls().size() == 3); // The selection itself keeps the root
        selection.select(hud, root);
        CHECK(aegis::editor::selectedRootsBelowRoot(document.tree(), selection).empty());
    }
}
