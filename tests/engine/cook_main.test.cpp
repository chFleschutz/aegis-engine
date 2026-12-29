#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.assets.store;
import aegis.core;
import aegis.engine;
import aegis.paths;
import aegis.project_file;

// The launcher of <Name>-Cook (cookMain): its command line, and the folders it cooks from. What a cook puts into the pak
// is tested in tests/asset_library/cook.test.cpp.

namespace
{
using namespace aegis;

// A scratch folder with an empty project and an engine content folder that holds one template, removed with it. It keeps
// what the cook logs.
class CookFolder
{
public:
    CookFolder()
    {
        static std::atomic<int> counter{ 0 };
        m_root = std::filesystem::temp_directory_path() / std::format("aegis-cook-main-test-{}-{}", assets::AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(paths::projectContent(project()));
        std::filesystem::create_directories(content());
        std::filesystem::copy_file(paths::content() / "unlit.template", content() / "only.template");
        log::setSink([this](const log::Message& message) { m_messages += std::format("{}\n", message.text); });
    }
    ~CookFolder()
    {
        log::setSink({});
        std::error_code error;
        std::filesystem::remove_all(m_root, error);
    }
    CookFolder(const CookFolder&) = delete;
    auto operator=(const CookFolder&) -> CookFolder& = delete;

    [[nodiscard]] auto project() const -> std::filesystem::path { return m_root / "project"; }
    [[nodiscard]] auto content() const -> std::filesystem::path { return m_root / "engine"; }
    [[nodiscard]] auto pak() const -> std::filesystem::path { return m_root / "Game.pak"; }
    [[nodiscard]] auto messages() const -> const std::string& { return m_messages; }

    // Writes the project file and the empty scenes 'scenes' of the project
    void writeProject(std::string_view projectFile, std::initializer_list<std::string_view> scenes) const
    {
        std::ofstream{ project() / PROJECT_FILE_NAME } << projectFile;
        for (const auto scene : scenes)
        {
            const auto file = paths::projectContent(project()) / scene;
            std::filesystem::create_directories(file.parent_path());
            std::ofstream{ file } << std::format(R"({{ "type": "Scene", "id": "{}", "version": 1, "types": {{}}, "entities": [] }})", assets::AssetId::generate().toString());
        }
    }

    // Runs `Game-Cook <args>` of a game that starts with 'startupScene', with this folder's project as the one compiled in
    // and no importer
    auto run(std::vector<std::string> args, std::string_view startupScene = {}) -> int
    {
        m_messages.clear();
        args.insert(args.begin(), "Game-Cook");
        std::vector<char*> argv{ std::from_range, args | std::views::transform([](std::string& arg) { return arg.data(); }) };
        return cookMain(GameModule{ .name = "Game", .startupScene = startupScene }, static_cast<int>(argv.size()), argv.data(), project(), nullptr);
    }

private:
    std::filesystem::path m_root;
    std::string m_messages;
};

// The paths of the assets in the pak 'pak'
auto cookedPaths(const std::filesystem::path& pak) -> std::vector<std::string>
{
    const auto store = assets::PakStore::open(pak);
    REQUIRE_MESSAGE(store, (store ? std::string{} : assets::describe(store.error())));
    return { std::from_range, (*store)->entries() | std::views::transform(&assets::AssetEntry::path) };
}

// The depfile of the pak 'pak'
auto depfileOf(const std::filesystem::path& pak) -> std::filesystem::path
{
    auto file = pak;
    file += ".d";
    return file;
}

auto textOf(const std::filesystem::path& file) -> std::string
{
    std::ifstream stream{ file, std::ios::binary };
    REQUIRE(stream);
    return { std::istreambuf_iterator<char>{ stream }, {} };
}
}

TEST_SUITE("engine::cookMain")
{
    TEST_CASE("cooks the engine content --content names, not the configured one")
    {
        CookFolder folder;
        const auto code = folder.run({ folder.pak().string(), "--content", folder.content().string() });
        REQUIRE_MESSAGE(code == exitSuccess, folder.messages());
        CHECK(cookedPaths(folder.pak()) == std::vector<std::string>{ "only.template" });
    }

    TEST_CASE("cooks the project --project names, not the configured one")
    {
        CookFolder folder;
        const auto other = folder.project().parent_path() / "other";
        std::filesystem::create_directories(paths::projectContent(other));
        std::filesystem::copy_file(paths::content() / "pbr.template", paths::projectContent(other) / "mine.template");
        std::ofstream{ other / PROJECT_FILE_NAME } << R"({ "cook": { "include": ["mine.template"] } })";

        const auto code = folder.run({ "--project", other.string(), "--content", folder.content().string(), folder.pak().string() });
        REQUIRE_MESSAGE(code == exitSuccess, folder.messages());
        CHECK(std::ranges::contains(cookedPaths(folder.pak()), "mine.template"));
    }

    TEST_CASE("refuses a bad command line and writes no pak")
    {
        CookFolder folder;
        const auto pak = folder.pak().string();
        const std::vector<std::pair<std::vector<std::string>, std::string_view>> lines{
            { {}, "No pak to write" },
            { { "--content", folder.content().string() }, "No pak to write" },
            { { pak, "--headless" }, "Unknown option '--headless'" },
            { { "-help" }, "Unknown option '-help'" },
            { { pak, "second.pak" }, "Unknown argument 'second.pak'" },
            { { pak, "--content" }, "--content needs a value" },
            { { pak, "--content", "" }, "--content needs a value" },
            { { pak, "--project" }, "--project needs a value" },
        };
        for (const auto& [args, message] : lines)
        {
            CAPTURE(message);
            CHECK(folder.run(args) == exitUsage);
            CHECK(folder.messages().contains(message));
            CHECK(folder.messages().contains("Try 'Game-Cook --help'."));
        }
        CHECK_FALSE(std::filesystem::exists(folder.pak()));
    }

    TEST_CASE("fails on an engine content folder that does not exist and names it")
    {
        CookFolder folder;
        const auto missing = (folder.content() / "missing").string();
        CHECK(folder.run({ folder.pak().string(), "--content", missing }) == exitFailure);
        CHECK(folder.messages().contains(missing));
        CHECK_FALSE(std::filesystem::exists(folder.pak()));
    }

    TEST_CASE("writes a depfile with the project file and every file and folder of both content folders")
    {
        CookFolder folder;
        const auto projectContent = paths::projectContent(folder.project());
        std::ofstream{ folder.project() / PROJECT_FILE_NAME } << "{}";
        std::filesystem::create_directories(folder.project() / ".aegis");
        std::filesystem::create_directories(projectContent / "empty");
        std::filesystem::create_directories(projectContent / "a folder");
        std::ofstream{ projectContent / "a folder" / "no asset.txt" } << "text";

        REQUIRE_MESSAGE(folder.run({ folder.pak().string(), "--content", folder.content().string() }) == exitSuccess, folder.messages());
        const std::vector<std::filesystem::path> inputs{
            folder.project() / PROJECT_FILE_NAME,
            projectContent,
            projectContent / "a folder",
            projectContent / "a folder" / "no asset.txt",
            projectContent / "empty",
            folder.content(),
            folder.content() / "only.template",
        };
        CHECK(textOf(depfileOf(folder.pak())) == depfileText(folder.pak(), inputs));
    }

    TEST_CASE("writes the depfile again when the pak is unchanged, without a project file the project lacks")
    {
        CookFolder folder;
        const std::vector<std::string> args{ folder.pak().string(), "--content", folder.content().string() };
        REQUIRE_MESSAGE(folder.run(args) == exitSuccess, folder.messages());
        const auto written = std::filesystem::last_write_time(folder.pak());
        const auto first = textOf(depfileOf(folder.pak()));
        CHECK_FALSE(first.contains(PROJECT_FILE_NAME));

        std::ofstream{ folder.content() / "notes.txt" } << "no asset";
        REQUIRE_MESSAGE(folder.run(args) == exitSuccess, folder.messages());
        CHECK(std::filesystem::last_write_time(folder.pak()) == written);
        const auto second = textOf(depfileOf(folder.pak()));
        CHECK_FALSE(first.contains("notes.txt"));
        CHECK(second.contains("notes.txt"));
    }

    TEST_CASE("writes absolute paths into the depfile for relative ones")
    {
        // The current folder, which goes back to what it was before the scratch folder is removed
        struct CurrentFolder
        {
            std::filesystem::path before{ std::filesystem::current_path() };
            ~CurrentFolder() { std::filesystem::current_path(before); }
        };
        CookFolder folder;
        const CurrentFolder current;
        const auto root = folder.pak().parent_path();
        std::filesystem::current_path(root);
        const auto relative = [&](const std::filesystem::path& path) { return path.lexically_relative(root).string(); };
        REQUIRE_MESSAGE(folder.run({ relative(folder.pak()), "--project", relative(folder.project()), "--content", relative(folder.content()) }) == exitSuccess,
            folder.messages());
        const std::vector<std::filesystem::path> inputs{
            paths::projectContent(folder.project()),
            folder.content(),
            folder.content() / "only.template",
        };
        CHECK(textOf(depfileOf(folder.pak())) == depfileText(folder.pak(), inputs));
    }

    TEST_CASE("writes no depfile when the cook fails, and fails when it cannot write the depfile")
    {
        CookFolder folder;
        const std::vector<std::string> args{ folder.pak().string(), "--content", folder.content().string() };
        std::ofstream{ folder.project() / PROJECT_FILE_NAME } << R"({ "cook": { "include": ["missing.template"] } })";
        CHECK(folder.run(args) == exitFailure);
        CHECK_FALSE(std::filesystem::exists(depfileOf(folder.pak())));

        std::filesystem::remove(folder.project() / PROJECT_FILE_NAME);
        std::filesystem::create_directories(depfileOf(folder.pak())); // A folder in the way
        CHECK(folder.run(args) == exitFailure);
        CHECK(folder.messages().contains("Failed to write the pak's depfile"));
    }

    TEST_CASE("fails when cook.exclude leaves out the startup scene and names both")
    {
        CookFolder folder;
        const std::vector<std::string> args{ folder.pak().string(), "--content", folder.content().string() };
        folder.writeProject(R"({ "cook": { "exclude": ["levels/"] } })", { "levels/first.scene", "menu.scene" });
        for (const auto scene : { "levels/first.scene", ".\\levels\\first.scene" })
        {
            CAPTURE(scene);
            CHECK(folder.run(args, scene) == exitFailure);
            CHECK(folder.messages().contains("cook.exclude"));
            CHECK(folder.messages().contains("'levels/first.scene'"));
        }
        CHECK_FALSE(std::filesystem::exists(folder.pak()));
        CHECK_FALSE(std::filesystem::exists(depfileOf(folder.pak())));

        REQUIRE_MESSAGE(folder.run(args, "menu.scene") == exitSuccess, folder.messages());
        CHECK_FALSE(std::ranges::contains(cookedPaths(folder.pak()), "levels/first.scene"));

        // Named in cook.include, it ships from the excluded folder
        folder.writeProject(R"({ "cook": { "include": ["levels/first.scene"], "exclude": ["levels/"] } })", {});
        REQUIRE_MESSAGE(folder.run(args, "levels/first.scene") == exitSuccess, folder.messages());
        CHECK(std::ranges::contains(cookedPaths(folder.pak()), "levels/first.scene"));
    }

    TEST_CASE("logs a warning for an excluded scene that another scene instances, and ships the icon from an excluded folder")
    {
        CookFolder folder;
        folder.writeProject(R"({ "icon": "ui/icon.template", "cook": { "exclude": ["parts/", "ui/"] } })", { "ui/debug.scene" });
        const auto content = paths::projectContent(folder.project());
        std::filesystem::copy_file(paths::content() / "pbr.template", content / "ui" / "icon.template");
        std::filesystem::create_directories(content / "parts");
        std::ofstream{ content / "parts" / "prop.scene" } << R"({ "type": "Scene", "id": "00000000000000a1", "version": 1, "types": {}, "entities": [] })";
        std::ofstream{ content / "level.scene" } << R"({ "type": "Scene", "id": "00000000000000a2", "version": 1, "types": { "SceneInstance": 1 },
            "entities": [ { "id": "0000000000000001", "name": "Prop", "components": { "SceneInstance": { "scene": "00000000000000a1" } } } ] })";

        REQUIRE_MESSAGE(folder.run({ folder.pak().string(), "--content", folder.content().string() }) == exitSuccess, folder.messages());
        CHECK(folder.messages().contains("'parts/prop.scene' is in cook.exclude but cooked all the same: 'level.scene' references it"));
        auto paths = cookedPaths(folder.pak());
        std::ranges::sort(paths);
        CHECK(paths == std::vector<std::string>{ "level.scene", "only.template", "parts/prop.scene", "ui/icon.template" });
    }

    TEST_CASE("names a wrong path of cook.exclude once, beside those of cook.include")
    {
        CookFolder folder;
        folder.writeProject(R"({ "cook": { "include": ["gone.scene"], "exclude": ["missing/"] } })", { "level.scene" });
        CHECK(folder.run({ folder.pak().string(), "--content", folder.content().string() }) == exitFailure);
        const auto& messages = folder.messages();
        CAPTURE(messages);
        CHECK(messages.contains("'gone.scene'"));
        REQUIRE(messages.contains("'missing/'"));
        CHECK(messages.find("'missing/'") == messages.rfind("'missing/'"));
    }
}

TEST_SUITE("engine::depfileText")
{
    TEST_CASE("lists the inputs after the target, one per line, in their order")
    {
        const std::vector<std::filesystem::path> inputs{ "C:/game/project.aegis", "C:/game/content", "C:/game/content/a.scene" };
        CHECK(depfileText("C:/build/Game.pak", inputs) == "C:/build/Game.pak: \\\n"
                                                          "  C:/game/project.aegis \\\n"
                                                          "  C:/game/content \\\n"
                                                          "  C:/game/content/a.scene\n");
        CHECK(depfileText("Game.pak", {}) == "Game.pak:\n");
    }

    TEST_CASE("escapes a space, # and $ in the target and the inputs, and keeps UTF-8 as it is")
    {
        const std::vector<std::filesystem::path> inputs{ u8"/My Game/Größe #1/漢字 $5.scene", "/plain-(1)_[x].meta" };
        CHECK(depfileText("/out dir/Game.pak", inputs) == "/out\\ dir/Game.pak: \\\n"
                                                          "  /My\\ Game/Größe\\ \\#1/漢字\\ $$5.scene \\\n"
                                                          "  /plain-(1)_[x].meta\n");
    }

    TEST_CASE("writes / for the platform's separator")
    {
        const std::vector<std::filesystem::path> inputs{ (std::filesystem::path{ "content" } / "models" / "box.obj").make_preferred() };
        CHECK(depfileText(std::filesystem::path{ "out/Game.pak" }.make_preferred(), inputs) == "out/Game.pak: \\\n  content/models/box.obj\n");
    }

#ifndef _WIN32
    TEST_CASE("doubles the backslashes before a space, which are part of a name on Linux")
    {
        const std::vector<std::filesystem::path> inputs{ "/a\\b", "/a\\ b" };
        CHECK(depfileText("p", inputs) == "p: \\\n  /a\\b \\\n  /a\\\\\\ b\n");
    }
#endif
}
