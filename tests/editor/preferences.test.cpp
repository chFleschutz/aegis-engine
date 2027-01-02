#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import test_support;

namespace
{
using aegis::editor::EditorPreferences;

// A fresh folder under the temp directory, removed afterwards.
struct TempFolder : test_support::TempFolder
{
    TempFolder() :
        test_support::TempFolder{ "aegis-prefs" }
    {
    }
};

void write(const std::filesystem::path& file, std::string_view text)
{
    std::ofstream stream{ file, std::ios::binary };
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
}

auto read(const std::filesystem::path& file) -> std::string
{
    std::ifstream stream{ file, std::ios::binary };
    return { std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
}

// The names in 'folder', sorted: what a save left there.
auto entries(const std::filesystem::path& folder) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator{ folder })
        names.push_back(entry.path().filename().string());
    std::ranges::sort(names);
    return names;
}
}

TEST_SUITE("editor::EditorPreferences")
{
    TEST_CASE("survives a save and load")
    {
        TempFolder folder;
        const auto file = folder.path() / "config" / "editor.json"; // The folder is created

        EditorPreferences saved;
        saved.cameraSpeed = 12.5f;
        saved.snapTranslate = 0.25f;
        saved.snapRotate = 45.0f;
        saved.snapScale = 0.5f;
        saved.showIcons = false;
        saved.showStats = true;
        saved.showGrid = false;
        saved.showBounds = true;
        saved.showLightRanges = false;
        saved.showLightRangesForAll = true;
        saved.showCameraFrusta = false;
        saved.showCameraFrustaForAll = true;
        saved.showPostProcessVolumes = false;
        saved.showPostProcessVolumesForAll = true;
        saved.showDecalBoxes = false;
        saved.showDecalBoxesForAll = true;
        saved.uiScale = 1.5f;
        saved.autosaveMinutes = 5;
        saved.drawerHeight = 0.6f;
        saved.fullViewportOnPlay = true;
        saved.recentProjects = { "C:/games/one", "C:/games/two" };
        REQUIRE(aegis::editor::savePreferences(saved, file));

        const auto loaded = aegis::editor::loadPreferences(file);
        REQUIRE(loaded);
        CHECK(loaded->cameraSpeed == saved.cameraSpeed);
        CHECK(loaded->snapTranslate == saved.snapTranslate);
        CHECK(loaded->snapRotate == saved.snapRotate);
        CHECK(loaded->snapScale == saved.snapScale);
        CHECK(loaded->showIcons == saved.showIcons);
        CHECK(loaded->showStats == saved.showStats);
        CHECK(loaded->showGrid == saved.showGrid);
        CHECK(loaded->showBounds == saved.showBounds);
        CHECK(loaded->showLightRanges == saved.showLightRanges);
        CHECK(loaded->showLightRangesForAll == saved.showLightRangesForAll);
        CHECK(loaded->showCameraFrusta == saved.showCameraFrusta);
        CHECK(loaded->showCameraFrustaForAll == saved.showCameraFrustaForAll);
        CHECK(loaded->showPostProcessVolumes == saved.showPostProcessVolumes);
        CHECK(loaded->showPostProcessVolumesForAll == saved.showPostProcessVolumesForAll);
        CHECK(loaded->showDecalBoxes == saved.showDecalBoxes);
        CHECK(loaded->showDecalBoxesForAll == saved.showDecalBoxesForAll);
        CHECK(loaded->uiScale == saved.uiScale);
        CHECK(loaded->autosaveMinutes == saved.autosaveMinutes);
        CHECK(loaded->drawerHeight == saved.drawerHeight);
        CHECK(loaded->fullViewportOnPlay == saved.fullViewportOnPlay);
        CHECK(loaded->recentProjects == saved.recentProjects);
    }

    TEST_CASE("are saved as JSON indented by two spaces, with one line end after it")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        REQUIRE(aegis::editor::savePreferences({}, file));

        // Not the whole text: it would name every preference
        const auto text = read(file);
        CHECK(text.starts_with("{\n  \""));
        CHECK(text.ends_with("\n}\n"));
        CHECK_FALSE(text.ends_with("\n\n"));
        CHECK_FALSE(text.contains('\r'));
    }

    TEST_CASE("loads the defaults when the file does not exist")
    {
        TempFolder folder;
        const auto loaded = aegis::editor::loadPreferences(folder.path() / "missing.json");
        REQUIRE(loaded);
        CHECK(loaded->cameraSpeed == EditorPreferences{}.cameraSpeed);
        CHECK(loaded->recentProjects.empty());
    }

    TEST_CASE("keeps the defaults of keys the file lacks and ignores unknown ones")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        write(file, R"({ "uiScale": 2.0, "somethingNew": true })");

        const auto loaded = aegis::editor::loadPreferences(file);
        REQUIRE(loaded);
        CHECK(loaded->uiScale == 2.0f);
        CHECK(loaded->cameraSpeed == EditorPreferences{}.cameraSpeed);
    }

    TEST_CASE("reads the viewport icons' toggle by its key")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        write(file, R"({ "showIcons": false })");

        const auto loaded = aegis::editor::loadPreferences(file);
        REQUIRE(loaded);
        CHECK_FALSE(loaded->showIcons);
        CHECK(EditorPreferences{}.showIcons);
    }

    TEST_CASE("reports a file that is not valid")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        write(file, "{ not json");

        CHECK_FALSE(aegis::editor::loadPreferences(file));
    }

    TEST_CASE("reports a file that is not valid as a JSON error that names the file")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        write(file, "{ not json");

        const auto loaded = aegis::editor::loadPreferences(file);
        REQUIRE_FALSE(loaded);
        CHECK(loaded.error().code == aegis::editor::ErrorCode::JsonFailed);
        CHECK(loaded.error().message.starts_with(std::format("'{}': ", file.string())));
    }

    TEST_CASE("reports an empty file as a JSON error, unlike a missing one")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        write(file, "");

        const auto loaded = aegis::editor::loadPreferences(file);
        REQUIRE_FALSE(loaded);
        CHECK(loaded.error().code == aegis::editor::ErrorCode::JsonFailed);
    }

    TEST_CASE("reports a file that cannot be opened by its path as it was given")
    {
        TempFolder folder; // A folder where the file should be: it exists and is no file to open

        const auto loaded = aegis::editor::loadPreferences(folder.path());
        REQUIRE_FALSE(loaded);
        CHECK(loaded.error().code == aegis::editor::ErrorCode::FileFailed);
        CHECK(loaded.error().message == std::format("cannot open '{}'", folder.path().string()));
    }

    TEST_CASE("keeps a file that is not valid beside the saved one")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        const std::string broken = R"({ "uiScale": 1.5, "recentProjects": ["C:/games/one" })";
        write(file, broken);
        REQUIRE_FALSE(aegis::editor::loadPreferences(file));

        const auto kept = aegis::editor::keepBrokenPreferences(file);
        REQUIRE(kept);
        CHECK(*kept == folder.path() / "editor.json.bad");
        CHECK_FALSE(std::filesystem::exists(file));

        EditorPreferences saved;
        saved.cameraSpeed = 12.5f;
        REQUIRE(aegis::editor::savePreferences(saved, file));
        CHECK(read(*kept) == broken);
        CHECK(aegis::editor::loadPreferences(file) == saved);
        CHECK(entries(folder.path()) == std::vector<std::string>{ "editor.json", "editor.json.bad" });
    }

    TEST_CASE("keeps only the last file that is not valid")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        write(file, "{ first");
        REQUIRE(aegis::editor::keepBrokenPreferences(file));
        write(file, "{ second");

        const auto kept = aegis::editor::keepBrokenPreferences(file);
        REQUIRE(kept);
        CHECK(read(*kept) == "{ second");
        CHECK(entries(folder.path()) == std::vector<std::string>{ "editor.json.bad" });
    }

    TEST_CASE("leaves a file that is not valid as it is when it cannot be kept")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        write(file, "{ not json");
        std::filesystem::create_directories(folder.path() / "editor.json.bad"); // No file can replace a folder

        const auto kept = aegis::editor::keepBrokenPreferences(file);
        REQUIRE_FALSE(kept);
        CHECK(kept.error().code == aegis::editor::ErrorCode::FileFailed);
        CHECK(kept.error().message.starts_with(std::format("cannot rename '{}' to '{}.bad': ", file.string(), file.string())));
        CHECK(read(file) == "{ not json");
    }

    TEST_CASE("a save that cannot replace its target leaves it unchanged and no temporary file")
    {
        // The target is a folder: the temporary file is written, but it can't replace the target
        TempFolder folder;
        const auto target = folder.path() / "editor.json";
        std::filesystem::create_directories(target);
        write(target / "kept.txt", "old");

        const auto saved = aegis::editor::savePreferences({}, target);
        REQUIRE_FALSE(saved);
        CHECK(saved.error().code == aegis::editor::ErrorCode::FileFailed);
        CHECK(saved.error().message.starts_with(std::format("cannot replace '{}': ", target.generic_string())));
        CHECK(read(target / "kept.txt") == "old");
        CHECK(entries(folder.path()) == std::vector<std::string>{ "editor.json" });
    }

    TEST_CASE("puts out-of-range values back into range when loading")
    {
        TempFolder folder;
        const auto file = folder.path() / "editor.json";
        write(file, R"({ "uiScale": 100.0, "snapTranslate": -1.0, "autosaveMinutes": 1000, "drawerHeight": 2.0 })");

        const auto loaded = aegis::editor::loadPreferences(file);
        REQUIRE(loaded);
        CHECK(loaded->uiScale <= 4.0f);
        CHECK(loaded->snapTranslate > 0.0f);
        CHECK(loaded->autosaveMinutes == aegis::editor::maxAutosaveMinutes);
        CHECK(loaded->drawerHeight == aegis::editor::maxDrawerHeight);
    }

    TEST_CASE("autosaves every two minutes by default and keeps zero as off")
    {
        CHECK(EditorPreferences{}.autosaveMinutes == 2);
        EditorPreferences preferences;
        preferences.autosaveMinutes = 0;
        preferences.clamp();
        CHECK(preferences.autosaveMinutes == 0);
        preferences.autosaveMinutes = -5;
        preferences.clamp();
        CHECK(preferences.autosaveMinutes == 0);
    }

    TEST_CASE("lists the most recent project first, once, up to a limit")
    {
        EditorPreferences preferences;
        preferences.addRecentProject("a", 3);
        preferences.addRecentProject("b", 3);
        preferences.addRecentProject("c", 3);
        preferences.addRecentProject("a", 3);
        CHECK(preferences.recentProjects == std::vector<std::string>{ "a", "c", "b" });

        preferences.addRecentProject("d", 3);
        CHECK(preferences.recentProjects == std::vector<std::string>{ "d", "a", "c" });
    }

    TEST_CASE("finds the UI scale among the steps")
    {
        CHECK(aegis::editor::uiScaleStep(0.75f) == 0);
        CHECK(aegis::editor::uiScaleStep(1.0f) == 1);
        CHECK(aegis::editor::uiScaleStep(2.0f) == 5);
        CHECK_FALSE(aegis::editor::uiScaleStep(1.3f));
        CHECK_FALSE(aegis::editor::uiScaleStep(4.0f));
    }

    TEST_CASE("labels a step by its percentage and any other scale as custom")
    {
        CHECK(aegis::editor::uiScaleLabel(1.0f) == "100%");
        CHECK(aegis::editor::uiScaleLabel(1.75f) == "175%");
        CHECK(aegis::editor::uiScaleLabel(1.3f) == "Custom (1.30)");
    }

    TEST_CASE("labels the effective scale with the monitor's")
    {
        CHECK(aegis::editor::effectiveScaleLabel(1.5f, 1.5f) == "\u00D7 1.5 monitor = 225%");
        CHECK(aegis::editor::effectiveScaleLabel(1.0f, 0.75f) == "\u00D7 1 monitor = 75%");
    }
}
