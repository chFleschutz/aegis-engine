#include <doctest/doctest.h>

import std;
import aegis.assets.data;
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

    // Runs `Game-Cook <args>`, with this folder's project as the one compiled in and no importer
    auto run(std::vector<std::string> args) -> int
    {
        m_messages.clear();
        args.insert(args.begin(), "Game-Cook");
        std::vector<char*> argv{ std::from_range, args | std::views::transform([](std::string& arg) { return arg.data(); }) };
        return cookMain(GameModule{ .name = "Game", .startupScene = {} }, static_cast<int>(argv.size()), argv.data(), project(), nullptr);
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
}
