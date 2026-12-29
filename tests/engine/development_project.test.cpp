#include <doctest/doctest.h>

import std;
import aegis.engine;
import aegis.paths;

// useDevelopmentProject's folders: where a development run keeps its save games and its pipeline cache. The store it
// hands over is tested with the asset library, the project file in project_file.test.cpp.

namespace
{
using namespace aegis;

// A project folder nobody made: it has no project file, so the defaults
auto noProject() -> std::filesystem::path
{
    return std::filesystem::temp_directory_path() / "aegis-development-project-test";
}
}

TEST_SUITE("engine::useDevelopmentProject")
{
    TEST_CASE("keeps save games in the project and the pipeline cache in the build tree")
    {
        AppDesc desc{ .project = noProject() };
        REQUIRE(useDevelopmentProject(desc, nullptr).has_value());
        CHECK(desc.saveFolder == paths::saved(noProject()));
        CHECK(desc.pipelineCacheFolder == paths::cache() / "pipelines");
        CHECK(desc.assetStore != nullptr);
    }

    // Reads the sample project's project file where the samples are checked out, and gets the defaults where not
    TEST_CASE("saves into the sample project without a project folder")
    {
        AppDesc desc;
        REQUIRE(useDevelopmentProject(desc, nullptr).has_value());
        CHECK(desc.saveFolder == paths::saved(paths::project()));
        CHECK(desc.project.empty());
    }

    TEST_CASE("keeps the folders its launcher named")
    {
        AppDesc desc{ .pipelineCacheFolder = "named/pipelines", .project = noProject(), .saveFolder = "named/saves" };
        REQUIRE(useDevelopmentProject(desc, nullptr).has_value());
        CHECK(desc.saveFolder == std::filesystem::path{ "named/saves" });
        CHECK(desc.pipelineCacheFolder == std::filesystem::path{ "named/pipelines" });
    }

    TEST_CASE("names no folder when told to keep none")
    {
        AppDesc desc{ .project = noProject() };
        REQUIRE(useDevelopmentProject(desc, nullptr, false).has_value());
        CHECK(desc.saveFolder.empty());
        CHECK(desc.pipelineCacheFolder.empty());
        CHECK(desc.assetStore != nullptr);

        AppDesc named{ .project = noProject(), .saveFolder = "named/saves" };
        REQUIRE(useDevelopmentProject(named, nullptr, false).has_value());
        CHECK(named.saveFolder == std::filesystem::path{ "named/saves" });
    }
}
