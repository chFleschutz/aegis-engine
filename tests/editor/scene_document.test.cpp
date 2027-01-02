#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.reflect;
import aegis.world;
import test_support;

namespace
{
using aegis::editor::EditorContext;
using aegis::editor::FileVersion;
using aegis::editor::readFileVersion;
using aegis::editor::SceneAction;
using aegis::editor::SceneDocument;
using aegis::reflect::TypeRegistry;
using aegis::world::World;
using Wait = SceneDocument::Wait;
using namespace std::chrono_literals;

void touch(const std::filesystem::path& file)
{
    std::filesystem::create_directories(file.parent_path());
    std::ofstream{ file } << "{}";
}

// Replaces the file, as another program does.
void write(const std::filesystem::path& file, std::string_view text)
{
    std::ofstream{ file, std::ios::binary } << text;
}

// An editor on a world, with the scene file 'scene' open (none: a new scene) and autosaves in a folder of its own.
struct Editor
{
    explicit Editor(std::optional<std::uint64_t> scene = 42)
    {
        context.setWorld(world);
        document.setAutosaveFolder(folder.path() / "autosave");
        touch(file);
        document.opened(scene, scene ? readFileVersion(file) : std::nullopt);
    }

    // An edit: the scene has unsaved changes from here on.
    void edit() { context.undoStack().markUnsaved(); }
    // An edit of a material file only, on the history as the material editor records it: Save has something to write, but
    // the scene has no unsaved changes.
    void editMaterial()
    {
        const auto value = aegis::reflect::Node::makeNumber(0.5);
        context.materials().open(1, "brick.material", {}).setParameter("roughness", value);
        context.undoStack().record(aegis::editor::MaterialEdit{ .material = 1, .parameter = "roughness", .newValue = value });
    }

    test_support::TempFolder folder{ "aegis-document" };                     // Removed with its files at the end
    std::filesystem::path file{ folder.path() / "content" / "scene.scene" }; // The scene's
    World world;
    EditorContext context;
    SceneDocument document{ context };
};

const FileVersion written{ .size = 1, .hash = 2 }; // What a save the shell reports wrote
const SceneAction open7{ .kind = SceneAction::Kind::Open, .scene = 7 };
const SceneAction quit{ .kind = SceneAction::Kind::Quit };
} // namespace

TEST_SUITE("editor::SceneDocument")
{
    TEST_CASE("runs an action at once without unsaved changes")
    {
        Editor editor;
        editor.document.request(open7);

        CHECK(editor.document.waiting() == Wait::None);
        CHECK(editor.document.takeAction() == open7);
        CHECK_FALSE(editor.document.takeAction()); // Once
    }

    TEST_CASE("opening the scene the shell loaded makes it current and forgets the history")
    {
        Editor editor;
        editor.edit();
        editor.document.opened(7, std::nullopt);

        CHECK(editor.document.scene() == 7u);
        CHECK(editor.context.scene() == 7u); // What instances in the world may not hold
        CHECK_FALSE(editor.document.unsaved());
        editor.document.opened(std::nullopt, std::nullopt);
        CHECK_FALSE(editor.document.scene());
        CHECK_FALSE(editor.context.scene());
    }

    TEST_CASE("open with unsaved changes asks first")
    {
        Editor editor;
        editor.edit();
        editor.document.request(open7);

        CHECK(editor.document.waiting() == Wait::Prompt);
        CHECK(editor.document.pending() == open7);
        CHECK_FALSE(editor.document.takeAction());

        SUBCASE("Save writes the file, then opens")
        {
            REQUIRE(editor.document.save(editor.file));
            editor.document.saved(written);
            CHECK_FALSE(editor.document.unsaved());
            CHECK(editor.document.waiting() == Wait::None);
            CHECK(editor.document.takeAction() == open7);
        }
        SUBCASE("Save of a scene without a file asks for a name, then opens")
        {
            CHECK_FALSE(editor.document.save({}));
            CHECK(editor.document.waiting() == Wait::SaveAs);
            CHECK(editor.document.pending() == open7);
            editor.document.savedAs(9, written);
            CHECK(editor.document.takeAction() == open7);
        }
        SUBCASE("a failed save discards nothing and drops the open")
        {
            REQUIRE(editor.document.save(editor.file));
            editor.document.saveFailed();
            CHECK(editor.document.unsaved());
            CHECK(editor.document.waiting() == Wait::None);
            CHECK_FALSE(editor.document.pending());
            CHECK_FALSE(editor.document.takeAction());
        }
        SUBCASE("Don't Save opens without saving")
        {
            editor.document.discard();
            CHECK(editor.document.unsaved()); // Until the shell opened the other scene
            CHECK(editor.document.takeAction() == open7);
        }
        SUBCASE("Cancel keeps the scene and drops the open")
        {
            editor.document.cancel();
            CHECK(editor.document.waiting() == Wait::None);
            CHECK(editor.document.unsaved());
            CHECK_FALSE(editor.document.takeAction());
        }
        SUBCASE("cancelling the name Save asked for drops the open")
        {
            CHECK_FALSE(editor.document.save({}));
            editor.document.cancel();
            CHECK_FALSE(editor.document.takeAction());
            CHECK(editor.document.unsaved());
        }
    }

    TEST_CASE("Save asks before it overwrites a file changed on disk")
    {
        TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types).has_value());
        const auto sceneText = [&types](std::uint64_t id, std::string name) {
            World other;
            other.registry().create(std::move(name));
            return aegis::editor::sceneText(other.registry(), types, id).value();
        };
        Editor editor;
        editor.edit();
        touch(editor.document.autosaveFile());
        write(editor.file, sceneText(42, "Pulled"));

        SUBCASE("Overwrite writes it, and the next save asks no more")
        {
            CHECK_FALSE(editor.document.save(editor.file));
            REQUIRE(editor.document.waiting() == Wait::FileChanged);
            CHECK(editor.document.unsaved());

            CHECK(editor.document.overwrite(editor.file));
            CHECK(editor.document.waiting() == Wait::None);
            const auto version = aegis::editor::writeSceneFile(editor.world.registry(), types, 42, editor.file);
            REQUIRE(version.has_value());
            editor.document.saved(*version);
            CHECK_FALSE(editor.document.unsaved());
            CHECK_FALSE(editor.document.fileChanged(editor.file));
            editor.edit();
            CHECK(editor.document.save(editor.file));
        }
        SUBCASE("Overwrite of a file that left the project meanwhile asks for a name")
        {
            CHECK_FALSE(editor.document.save(editor.file));
            CHECK_FALSE(editor.document.overwrite({}));
            CHECK(editor.document.waiting() == Wait::SaveAs);
        }
        SUBCASE("Reload opens the scene again and discards its changes with their autosave")
        {
            CHECK_FALSE(editor.document.save(editor.file));
            REQUIRE(editor.document.reload(editor.file, types).has_value());
            CHECK(editor.document.waiting() == Wait::None);
            CHECK(editor.document.takeAction() == SceneAction{ .kind = SceneAction::Kind::Open, .scene = 42 });
            CHECK_FALSE(std::filesystem::exists(editor.document.autosaveFile()));
        }
        SUBCASE("Reload of a file that is not this scene any more loses nothing and keeps asking")
        {
            SUBCASE("with a merge conflict")
            {
                write(editor.file, "<<<<<<< HEAD\n" + sceneText(42, "Pulled"));
            }
            SUBCASE("with another scene")
            {
                write(editor.file, sceneText(43, "Pulled"));
            }
            SUBCASE("gone")
            {
                std::filesystem::remove(editor.file);
            }
            editor.document.request(open7);
            write(editor.folder.path() / "content" / "other.scene", "changed");
            CHECK_FALSE(editor.document.save(editor.folder.path() / "content" / "other.scene"));
            CHECK_FALSE(editor.document.reload(editor.file, types).has_value());
            CHECK(editor.document.waiting() == Wait::FileChanged);
            CHECK(editor.document.unsaved());
            CHECK_FALSE(editor.document.takeAction());
            CHECK(std::filesystem::exists(editor.document.autosaveFile()));
        }
        SUBCASE("Cancel keeps the changes, and the next save asks again")
        {
            CHECK_FALSE(editor.document.save(editor.file));
            editor.document.cancel();
            CHECK(editor.document.waiting() == Wait::None);
            CHECK(editor.document.unsaved());
            CHECK_FALSE(editor.document.save(editor.file));
            CHECK(editor.document.waiting() == Wait::FileChanged);
        }
        SUBCASE("asked for by the unsaved-changes prompt")
        {
            editor.document.request(open7);
            CHECK_FALSE(editor.document.save(editor.file));
            CHECK(editor.document.waiting() == Wait::FileChanged);
            SUBCASE("Overwrite goes on with the open")
            {
                REQUIRE(editor.document.overwrite(editor.file));
                editor.document.saved(written);
                CHECK(editor.document.takeAction() == open7);
            }
            SUBCASE("Reload drops the open and shows the file's version")
            {
                REQUIRE(editor.document.reload(editor.file, types).has_value());
                CHECK(editor.document.takeAction() == SceneAction{ .kind = SceneAction::Kind::Open, .scene = 42 });
                CHECK_FALSE(editor.document.takeAction());
            }
        }
    }

    TEST_CASE("Save asks about a changed file without unsaved changes too, but leaving the scene doesn't")
    {
        Editor editor;
        write(editor.file, "another version");

        SUBCASE("Save")
        {
            CHECK_FALSE(editor.document.save(editor.file));
            CHECK(editor.document.waiting() == Wait::FileChanged);
            // An autosave not restored yet isn't what the overwrite saved
            touch(editor.document.autosaveFile());
            CHECK(editor.document.overwrite(editor.file));
            editor.document.saved(written);
            CHECK(std::filesystem::exists(editor.document.autosaveFile()));
        }
        SUBCASE("the unsaved-changes prompt's Save with only a material edited")
        {
            editor.editMaterial();
            editor.document.request(open7);
            editor.context.materials().find(1)->markSaved(); // The shell wrote it
            CHECK_FALSE(editor.document.save(editor.file));
            CHECK(editor.document.takeAction() == open7);
        }
    }

    TEST_CASE("Save drops the action that waited while another file's edits could not be written")
    {
        Editor editor;
        editor.editMaterial(); // Its file is gone: no save writes it
        const auto& material = *editor.context.materials().find(1);

        SUBCASE("and writes the scene")
        {
            editor.edit();
            editor.document.request(open7);
            CHECK(editor.document.save(editor.file));
            editor.document.saved(written);
            CHECK_FALSE(editor.context.sceneUnsaved());
        }
        SUBCASE("of a scene without changes")
        {
            editor.document.request(open7);
            CHECK_FALSE(editor.document.save(editor.file));
        }
        SUBCASE("before Save As asks for a name")
        {
            editor.document.opened(std::nullopt, std::nullopt);
            editor.edit();
            editor.document.request(open7);
            CHECK_FALSE(editor.document.save({}));
            CHECK(editor.document.waiting() == Wait::SaveAs);
            editor.document.savedAs(9, written);
        }
        SUBCASE("before the changed-file prompt")
        {
            editor.edit();
            editor.document.request(open7);
            write(editor.file, "another version");
            CHECK_FALSE(editor.document.save(editor.file));
            CHECK(editor.document.waiting() == Wait::FileChanged);
            CHECK(editor.document.overwrite(editor.file));
            editor.document.saved(written);
        }
        CHECK(editor.document.waiting() == Wait::None);
        CHECK_FALSE(editor.document.pending());
        CHECK_FALSE(editor.document.takeAction());
        CHECK(material.dirty());

        // Asked again, it waits for that file alone, whose edits Don't Save then loses
        editor.document.request(quit);
        CHECK(editor.document.waiting() == Wait::Prompt);
        CHECK_FALSE(editor.context.sceneUnsaved());
        editor.document.discard();
        CHECK(editor.document.takeAction() == quit);
    }

    TEST_CASE("nothing is unsaved once the only edit, of another file, is discarded")
    {
        Editor editor;
        editor.editMaterial();
        CHECK(editor.document.unsaved());
        editor.context.materials().find(1)->revert(); // The entry stays in the history
        CHECK_FALSE(editor.document.unsaved());
        CHECK(editor.document.canClose());
    }

    TEST_CASE("only other contents count as a changed file")
    {
        Editor editor;
        CHECK_FALSE(editor.document.fileChanged(editor.file));

        SUBCASE("the same contents written again (a checkout back) don't")
        {
            write(editor.file, "another version");
            CHECK(editor.document.fileChanged(editor.file));
            touch(editor.file);
            std::filesystem::last_write_time(editor.file, std::filesystem::file_time_type::clock::now() + 1h);
            CHECK_FALSE(editor.document.fileChanged(editor.file));
        }
        SUBCASE("a change of the same size does")
        {
            write(editor.file, "[]");
            CHECK(editor.document.fileChanged(editor.file));
        }
        SUBCASE("a file that is gone doesn't: a save overwrites nothing")
        {
            std::filesystem::remove(editor.file);
            CHECK_FALSE(editor.document.fileChanged(editor.file));
        }
        SUBCASE("the editor's own save and autosave don't")
        {
            TypeRegistry types;
            REQUIRE(aegis::world::registerComponents(types).has_value());
            editor.edit();
            REQUIRE(editor.document.autosave(types, std::chrono::steady_clock::now()).has_value());
            CHECK_FALSE(editor.document.fileChanged(editor.file));
            REQUIRE(editor.document.save(editor.file));
            const auto version = aegis::editor::writeSceneFile(editor.world.registry(), types, 42, editor.file);
            REQUIRE(version.has_value());
            editor.document.saved(*version);
            CHECK_FALSE(editor.document.fileChanged(editor.file));
        }
        SUBCASE("Save As goes on with the new file")
        {
            const auto other = editor.folder.path() / "content" / "other.scene";
            write(other, "other");
            editor.document.savedAs(9, aegis::editor::fileVersion("other"));
            CHECK_FALSE(editor.document.fileChanged(other));
        }
        SUBCASE("a file whose version at the load is unknown does, until the next save")
        {
            SUBCASE("not read")
            {
                editor.document.opened(42, std::nullopt);
            }
            SUBCASE("changed around the load")
            {
                editor.document.fileUnknown();
            }
            CHECK(editor.document.fileChanged(editor.file));
            editor.document.saved(*readFileVersion(editor.file));
            CHECK_FALSE(editor.document.fileChanged(editor.file));
        }
    }

    TEST_CASE("the changed-file prompt says that Reload loses unsaved changes")
    {
        CHECK(aegis::editor::fileChangedText("a.scene", true).contains("the scene's unsaved changes will be lost"));
        CHECK_FALSE(aegis::editor::fileChangedText("a.scene", false).contains("lost"));
        CHECK(aegis::editor::fileChangedText("a.scene", false).starts_with("a.scene changed on disk"));
    }

    TEST_CASE("no shortcut reaches the scene while the document waits for an answer")
    {
        constexpr std::array<std::string_view, 7> actions{ "file.new", "file.open", "file.save", "file.saveAs", "edit.undo", "edit.delete", "play.toggle" };
        Editor editor;
        editor.edit();
        for (const auto action : actions)
            CHECK(editor.document.takesShortcut(action));

        SUBCASE("in the unsaved-changes prompt")
        {
            editor.document.request(open7);
        }
        SUBCASE("in Save As")
        {
            editor.document.requestSaveAs();
        }
        SUBCASE("in the changed-file prompt")
        {
            write(editor.file, "another version");
            CHECK_FALSE(editor.document.save(editor.file));
        }
        for (const auto action : actions)
            CHECK_FALSE(editor.document.takesShortcut(action));
        CHECK(editor.document.takesShortcut("play.release")); // The game may hold the cursor the dialog needs

        editor.document.cancel();
        for (const auto action : actions)
            CHECK(editor.document.takesShortcut(action));
    }

    TEST_CASE("Save As makes the new file the current scene")
    {
        Editor editor;
        editor.edit();
        const auto before = editor.document.autosaveFile();
        touch(before);

        editor.document.requestSaveAs();
        CHECK(editor.document.waiting() == Wait::SaveAs);
        editor.document.savedAs(9, written);

        CHECK(editor.document.scene() == 9u);
        CHECK(editor.context.scene() == 9u);
        CHECK_FALSE(editor.document.unsaved());
        CHECK(editor.document.waiting() == Wait::None);
        CHECK_FALSE(std::filesystem::exists(before)); // The old scene's autosave held the changes it saved
        CHECK(editor.document.autosaveFile() != before);
        CHECK_FALSE(editor.document.takeAction());
    }

    TEST_CASE("Save deletes the scene's autosave")
    {
        Editor editor;
        editor.edit();
        touch(editor.document.autosaveFile());
        REQUIRE(editor.document.save(editor.file));
        editor.document.saved(written);

        CHECK_FALSE(std::filesystem::exists(editor.document.autosaveFile()));
    }

    TEST_CASE("closing while dirty asks first and quits once answered")
    {
        Editor editor;
        CHECK(editor.document.canClose());

        editor.edit();
        CHECK_FALSE(editor.document.canClose());
        CHECK(editor.document.waiting() == Wait::Prompt);
        CHECK(editor.document.pending() == quit);

        SUBCASE("asking again while the close waits keeps it")
        {
            CHECK_FALSE(editor.document.canClose());
            CHECK(editor.document.pending() == quit);
        }
        SUBCASE("an action that waits already is not replaced by the close")
        {
            editor.document.cancel();
            editor.document.request(open7);
            CHECK_FALSE(editor.document.canClose());
            CHECK(editor.document.pending() == open7);
        }
        SUBCASE("Save As that is open stays open")
        {
            editor.document.cancel();
            editor.document.requestSaveAs();
            CHECK_FALSE(editor.document.canClose());
            CHECK(editor.document.waiting() == Wait::SaveAs);
            CHECK_FALSE(editor.document.pending());
        }
        SUBCASE("Don't Save quits")
        {
            editor.document.discard();
            CHECK(editor.document.takeAction() == quit);
        }
    }

    TEST_CASE("an autosave is due after the preference's minutes of unsaved changes")
    {
        Editor editor;
        TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types).has_value());
        editor.context.preferences().autosaveMinutes = 5;
        const auto start = std::chrono::steady_clock::time_point{} + 1h;

        CHECK_FALSE(editor.document.update(start + 10min)); // Saved: never due

        editor.edit();
        CHECK_FALSE(editor.document.update(start)); // The changes begin
        CHECK_FALSE(editor.document.update(start + 4min));
        REQUIRE(editor.document.update(start + 5min));

        REQUIRE(editor.document.autosave(types, start + 5min).has_value());
        CHECK(std::filesystem::exists(editor.document.autosaveFile()));
        CHECK_FALSE(editor.document.update(start + 9min)); // Five minutes from the last autosave
        CHECK(editor.document.update(start + 10min));

        SUBCASE("not with autosaving off")
        {
            editor.context.preferences().autosaveMinutes = 0;
            CHECK_FALSE(editor.document.update(start + 60min));
        }
        SUBCASE("not without an autosave folder")
        {
            editor.document.setAutosaveFolder({});
            CHECK_FALSE(editor.document.update(start + 60min));
        }
    }

    TEST_CASE("offers an autosave newer than the scene file and restores it")
    {
        Editor editor;
        const auto& sceneFile = editor.file;
        std::filesystem::last_write_time(sceneFile, std::filesystem::file_time_type::clock::now() - 1h);
        const auto autosave = editor.document.autosaveFile();
        touch(autosave);

        editor.document.offerRecovery(sceneFile);
        REQUIRE(editor.document.recovery());
        CHECK(editor.document.recovery()->file == autosave);

        SUBCASE("Restore asks the shell to restore it, and the scene keeps its file, unsaved")
        {
            editor.document.restoreRecovery();
            CHECK_FALSE(editor.document.recovery());
            CHECK(editor.document.takeAction() == SceneAction{ .kind = SceneAction::Kind::Restore, .autosave = autosave });
            editor.document.restored();
            CHECK(editor.document.scene() == 42u);
            CHECK(editor.document.unsaved());
            CHECK_FALSE(editor.context.undoStack().canUndo());
        }
        SUBCASE("a failed restore reopens the scene")
        {
            editor.document.restoreRecovery();
            CHECK(editor.document.takeAction()->kind == SceneAction::Kind::Restore);
            editor.document.restoreFailed();
            CHECK(editor.document.takeAction() == SceneAction{ .kind = SceneAction::Kind::Open, .scene = 42 });
        }
        SUBCASE("Discard deletes it")
        {
            editor.document.discardRecovery();
            CHECK_FALSE(editor.document.recovery());
            CHECK_FALSE(std::filesystem::exists(autosave));
        }
        SUBCASE("an edit hides the offer and keeps the autosave")
        {
            editor.edit();
            CHECK_FALSE(editor.document.update(std::chrono::steady_clock::now()));
            CHECK_FALSE(editor.document.recovery());
            CHECK(std::filesystem::exists(autosave));
        }
        SUBCASE("opening another scene hides the offer")
        {
            editor.document.opened(7, std::nullopt);
            CHECK_FALSE(editor.document.recovery());
        }
    }

    // The world is the scene as its file has it, so nothing saved or discarded holds what the autosave has
    TEST_CASE("an autosave not restored yet outlives a save of the scene without unsaved changes")
    {
        Editor editor;
        const auto& sceneFile = editor.file;
        std::filesystem::last_write_time(sceneFile, std::filesystem::file_time_type::clock::now() - 1h);
        const auto autosave = editor.document.autosaveFile();
        touch(autosave);
        editor.document.offerRecovery(sceneFile);
        REQUIRE(editor.document.recovery());

        SUBCASE("Save writes no scene, which would be newer than the autosave, and keeps the offer")
        {
            CHECK_FALSE(editor.document.save(editor.file));
            CHECK(editor.document.waiting() == Wait::None);
            CHECK_FALSE(editor.document.takeAction());
            CHECK(editor.document.recovery());
        }
        SUBCASE("Save with only a material edited writes no scene, and the open it was asked for runs")
        {
            editor.editMaterial();
            editor.document.request(open7);
            REQUIRE(editor.document.waiting() == Wait::Prompt);
            editor.context.materials().find(1)->markSaved(); // The shell wrote it
            CHECK_FALSE(editor.document.save(editor.file));
            CHECK_FALSE(editor.document.unsaved());
            CHECK(editor.document.waiting() == Wait::None);
            CHECK(editor.document.takeAction() == open7);
        }
        SUBCASE("Don't Save with only a material edited discards no change of the scene")
        {
            editor.editMaterial();
            editor.document.request(open7);
            editor.document.discard();
            CHECK(editor.document.takeAction() == open7);
        }
        SUBCASE("a material edit autosaves no scene over it")
        {
            const auto before = std::filesystem::last_write_time(sceneFile) + 1min;
            std::filesystem::last_write_time(autosave, before);
            TypeRegistry types;
            REQUIRE(aegis::world::registerComponents(types).has_value());
            editor.editMaterial();
            const auto now = std::chrono::steady_clock::now();
            CHECK_FALSE(editor.document.update(now));
            CHECK_FALSE(editor.document.update(now + 24h));
            CHECK(editor.document.recovery());
            CHECK(editor.document.autosave(types, now).has_value()); // Play asks for one
            CHECK(std::filesystem::last_write_time(autosave) == before);
        }
        SUBCASE("Save As leaves it to the old scene, and the bar with it")
        {
            editor.document.requestSaveAs();
            editor.document.savedAs(9, written);
            CHECK_FALSE(editor.document.recovery());
            editor.document.opened(42, readFileVersion(sceneFile));
            editor.document.offerRecovery(sceneFile);
            CHECK(editor.document.recovery());
        }
        CHECK(std::filesystem::exists(autosave));
    }

    TEST_CASE("a restored autosave is deleted once the scene is saved")
    {
        Editor editor;
        const auto autosave = editor.document.autosaveFile();
        touch(autosave);
        editor.document.offerRecovery({});
        editor.document.restoreRecovery();
        REQUIRE(editor.document.takeAction());
        editor.document.restored();

        REQUIRE(editor.document.save(editor.file));
        editor.document.saved(written);
        CHECK_FALSE(std::filesystem::exists(autosave));
    }

    TEST_CASE("offers no autosave older than the scene file")
    {
        Editor editor;
        const auto autosave = editor.document.autosaveFile();
        touch(autosave);
        std::filesystem::last_write_time(autosave, std::filesystem::file_time_type::clock::now() - 1h);
        const auto& sceneFile = editor.file;

        editor.document.offerRecovery(sceneFile);
        CHECK_FALSE(editor.document.recovery());
    }

    TEST_CASE("a failed restore of a new scene starts a new one")
    {
        Editor editor{ std::nullopt };
        touch(editor.document.autosaveFile());
        editor.document.offerRecovery({});
        REQUIRE(editor.document.recovery());

        editor.document.restoreRecovery();
        CHECK(editor.document.takeAction()->kind == SceneAction::Kind::Restore);
        editor.document.restoreFailed();
        CHECK(editor.document.takeAction() == SceneAction{ .kind = SceneAction::Kind::New });
    }
}
