#include <doctest/doctest.h>

import std;
import aegis.paths;

TEST_SUITE("paths::userFolder")
{
    using aegis::paths::FolderConvention;
    using aegis::paths::userFolder;
    using aegis::paths::UserFolder;
    using std::filesystem::path;

    // A fake environment: only the variables listed are set.
    auto environment(std::initializer_list<std::pair<std::string_view, path>> variables) -> aegis::paths::Environment
    {
        return [list = std::vector(variables)](std::string_view name) {
            const auto found = std::ranges::find(list, name, &std::pair<std::string_view, path>::first);
            return found == list.end() ? path{} : found->second;
        };
    }

    const auto windows = environment({ { "APPDATA", "C:/Users/u/AppData/Roaming" }, { "LOCALAPPDATA", "C:/Users/u/AppData/Local" } });

    TEST_CASE("Windows keeps data in APPDATA and state and cache in LOCALAPPDATA")
    {
        CHECK(userFolder(UserFolder::Data, "Examples", windows, FolderConvention::Windows) == path{ "C:/Users/u/AppData/Roaming" } / "Examples");
        CHECK(userFolder(UserFolder::State, "Examples", windows, FolderConvention::Windows) == path{ "C:/Users/u/AppData/Local" } / "Examples");
        CHECK(userFolder(UserFolder::Cache, "Examples", windows, FolderConvention::Windows) == path{ "C:/Users/u/AppData/Local" } / "Examples");
    }

    TEST_CASE("Windows without its variable is an error naming it")
    {
        const auto data = userFolder(UserFolder::Data, "Examples", environment({ { "LOCALAPPDATA", "local" } }), FolderConvention::Windows);
        REQUIRE_FALSE(data);
        CHECK(data.error().find("APPDATA") != std::string::npos);

        const auto state = userFolder(UserFolder::State, "Examples", environment({ { "APPDATA", "roaming" } }), FolderConvention::Windows);
        REQUIRE_FALSE(state);
        CHECK(state.error().find("LOCALAPPDATA") != std::string::npos);
    }

    TEST_CASE("Windows ignores HOME")
    {
        CHECK_FALSE(userFolder(UserFolder::Data, "Examples", environment({ { "HOME", "/home/u" } }), FolderConvention::Windows));
    }

    TEST_CASE("XDG takes each folder's own variable when it is set")
    {
        const auto set = environment({
            { "XDG_DATA_HOME", "/xdg/data" },
            { "XDG_STATE_HOME", "/xdg/state" },
            { "XDG_CACHE_HOME", "/xdg/cache" },
            { "HOME", "/home/u" },
        });
        CHECK(userFolder(UserFolder::Data, "Examples", set, FolderConvention::Xdg) == path{ "/xdg/data" } / "Examples");
        CHECK(userFolder(UserFolder::State, "Examples", set, FolderConvention::Xdg) == path{ "/xdg/state" } / "Examples");
        CHECK(userFolder(UserFolder::Cache, "Examples", set, FolderConvention::Xdg) == path{ "/xdg/cache" } / "Examples");
    }

    TEST_CASE("XDG falls back to the defaults under HOME")
    {
        const auto home = environment({ { "HOME", "/home/u" } });
        CHECK(userFolder(UserFolder::Data, "Examples", home, FolderConvention::Xdg) == path{ "/home/u" } / ".local" / "share" / "Examples");
        CHECK(userFolder(UserFolder::State, "Examples", home, FolderConvention::Xdg) == path{ "/home/u" } / ".local" / "state" / "Examples");
        CHECK(userFolder(UserFolder::Cache, "Examples", home, FolderConvention::Xdg) == path{ "/home/u" } / ".cache" / "Examples");
    }

    TEST_CASE("XDG ignores a relative variable, as the spec says")
    {
        const auto relative = environment({ { "XDG_DATA_HOME", "data" }, { "HOME", "/home/u" } });
        CHECK(userFolder(UserFolder::Data, "Examples", relative, FolderConvention::Xdg) == path{ "/home/u" } / ".local" / "share" / "Examples");
    }

    TEST_CASE("XDG without its variable or HOME is an error naming both")
    {
        const auto data = userFolder(UserFolder::Data, "Examples", environment({ { "XDG_STATE_HOME", "/xdg/state" } }), FolderConvention::Xdg);
        REQUIRE_FALSE(data);
        CHECK(data.error().find("XDG_DATA_HOME") != std::string::npos);
        CHECK(data.error().find("HOME") != std::string::npos);
    }

    TEST_CASE("XDG ignores the Windows variables")
    {
        CHECK_FALSE(userFolder(UserFolder::Data, "Examples", windows, FolderConvention::Xdg));
    }

    TEST_CASE("an empty game name is an error")
    {
        CHECK_FALSE(userFolder(UserFolder::Data, "", windows, FolderConvention::Windows));
        CHECK_FALSE(userFolder(UserFolder::Data, "", environment({ { "HOME", "/home/u" } }), FolderConvention::Xdg));
    }
}
