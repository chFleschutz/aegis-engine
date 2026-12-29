#include <doctest/doctest.h>

import std;
import aegis.editor.core;

namespace
{
using aegis::editor::PaletteKind;
using aegis::editor::PalettePick;
using aegis::editor::RecentPicks;
using Picks = std::vector<PalettePick>;

// A fresh folder under the temp directory, removed afterwards.
class TempFolder
{
public:
    TempFolder() :
        m_path{ std::filesystem::temp_directory_path() / std::format("aegis-picks-{}", std::chrono::steady_clock::now().time_since_epoch().count()) }
    {
        std::filesystem::create_directories(m_path);
    }
    ~TempFolder()
    {
        std::error_code error;
        std::filesystem::remove_all(m_path, error);
    }

    [[nodiscard]] auto path() const -> const std::filesystem::path& { return m_path; }

private:
    std::filesystem::path m_path;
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

auto action(std::string id) -> PalettePick
{
    return { .kind = PaletteKind::Action, .key = std::move(id) };
}
}

TEST_SUITE("editor::RecentPicks")
{
    TEST_CASE("lists the most recent pick first, once")
    {
        RecentPicks picks;
        picks.add(action("file.save"));
        picks.add({ .kind = PaletteKind::Entity, .key = "42" });
        picks.add(action("file.save"));
        CHECK(picks.picks == Picks{ action("file.save"), { .kind = PaletteKind::Entity, .key = "42" } });
    }

    TEST_CASE("tells picks of different kinds with the same key apart")
    {
        RecentPicks picks;
        picks.add({ .kind = PaletteKind::Asset, .key = "7" });
        picks.add({ .kind = PaletteKind::Entity, .key = "7" });
        CHECK(picks.picks.size() == 2);
    }

    TEST_CASE("keeps at most the limit of picks, dropping the oldest")
    {
        RecentPicks picks;
        for (std::size_t i = 0; i <= RecentPicks::limit; ++i)
            picks.add(action(std::format("action.{}", i)));
        REQUIRE(picks.picks.size() == RecentPicks::limit);
        CHECK(picks.picks.front() == action(std::format("action.{}", RecentPicks::limit)));
        CHECK(std::ranges::find(picks.picks, action("action.0")) == picks.picks.end());
    }

    TEST_CASE("keeps the picks of every kind across a save and load")
    {
        TempFolder folder;
        const auto file = aegis::editor::recentPicksPath(folder.path()); // The folders are created
        const RecentPicks saved{ .picks = {
                                     { .kind = PaletteKind::Scene, .key = "scenes/sponza.scene" },
                                     { .kind = PaletteKind::Asset, .key = "1234567890123456789" },
                                     { .kind = PaletteKind::Entity, .key = "987" },
                                     { .kind = PaletteKind::Panel, .key = "Renderer" },
                                     action("view.palette"),
                                 } };
        REQUIRE(aegis::editor::saveRecentPicks(saved, file));

        const auto loaded = aegis::editor::loadRecentPicks(file);
        REQUIRE(loaded);
        CHECK(*loaded == saved);
    }

    TEST_CASE("are saved as JSON indented by two spaces, with one line end after it")
    {
        TempFolder folder;
        const auto file = aegis::editor::recentPicksPath(folder.path());
        const RecentPicks saved{ .picks = { { .kind = PaletteKind::Scene, .key = "scenes/sponza.scene" }, action("view.palette") } };
        REQUIRE(aegis::editor::saveRecentPicks(saved, file));
        CHECK(read(file) == "{\n  \"picks\": [\n"
                            "    {\n      \"kind\": \"scene\",\n      \"key\": \"scenes/sponza.scene\"\n    },\n"
                            "    {\n      \"kind\": \"action\",\n      \"key\": \"view.palette\"\n    }\n"
                            "  ]\n}\n");
    }

    TEST_CASE("has no picks when the file does not exist")
    {
        TempFolder folder;
        const auto loaded = aegis::editor::loadRecentPicks(folder.path() / "missing.json");
        REQUIRE(loaded);
        CHECK(loaded->picks.empty());
    }

    TEST_CASE("cuts a hand-edited file to the limit without duplicates or unknown kinds, in its order")
    {
        TempFolder folder;
        const auto file = folder.path() / "recent_picks.json";
        std::string list;
        for (std::size_t i = 0; i < RecentPicks::limit + 2; ++i)
            list += std::format(R"({{ "kind": "action", "key": "a.{}" }}, )", i);
        write(file, std::format(R"({{ "picks": [ {{ "kind": "setting", "key": "x" }}, {{ "kind": "action", "key": "a.0" }}, {} {{ "kind": "entity", "key": "1" }} ] }})", list));

        const auto loaded = aegis::editor::loadRecentPicks(file);
        REQUIRE(loaded);
        REQUIRE(loaded->picks.size() == RecentPicks::limit);
        CHECK(loaded->picks[0] == action("a.0"));
        CHECK(loaded->picks[1] == action("a.1"));
        CHECK(std::ranges::count(loaded->picks, action("a.0")) == 1);
        CHECK(std::ranges::none_of(loaded->picks, [](const PalettePick& pick) { return pick.key == "x"; }));
    }

    TEST_CASE("reports a picks file that is not valid")
    {
        TempFolder folder;
        const auto file = folder.path() / "recent_picks.json";
        write(file, "{ not json");
        CHECK_FALSE(aegis::editor::loadRecentPicks(file));
    }

    TEST_CASE("reports a picks file that is not valid as a JSON error that names the file")
    {
        TempFolder folder;
        const auto file = folder.path() / "recent_picks.json";
        write(file, "{ not json");

        const auto loaded = aegis::editor::loadRecentPicks(file);
        REQUIRE_FALSE(loaded);
        CHECK(loaded.error().code == aegis::editor::ErrorCode::JsonFailed);
        CHECK(loaded.error().message.starts_with(std::format("'{}': ", file.string())));
    }

    TEST_CASE("reports an empty picks file as a JSON error, unlike a missing one")
    {
        TempFolder folder;
        const auto file = folder.path() / "recent_picks.json";
        write(file, "");

        const auto loaded = aegis::editor::loadRecentPicks(file);
        REQUIRE_FALSE(loaded);
        CHECK(loaded.error().code == aegis::editor::ErrorCode::JsonFailed);
    }

    TEST_CASE("reports a picks file that cannot be opened by its path as it was given")
    {
        TempFolder folder; // A folder where the file should be: it exists and is no file to open

        const auto loaded = aegis::editor::loadRecentPicks(folder.path());
        REQUIRE_FALSE(loaded);
        CHECK(loaded.error().code == aegis::editor::ErrorCode::FileFailed);
        CHECK(loaded.error().message == std::format("cannot open '{}'", folder.path().string()));
    }
}
