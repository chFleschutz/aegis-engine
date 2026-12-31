#include <doctest/doctest.h>

import std;
import aegis.engine;
import aegis.paths;
import test_support;

// useDevelopmentProject's folders: where a development run keeps its save games and its pipeline cache. The store it
// hands over is tested with the asset library, the project file in project_file.test.cpp. That a folder stays empty
// without paths::project() or paths::cache() has no case: only a Shipping build without their variables has neither,
// and both are read once per process.

namespace
{
using namespace aegis;

// An empty project folder: it has no project file, so the defaults
struct EmptyProject : test_support::TempFolder
{
    EmptyProject() :
        test_support::TempFolder{ "aegis-development-project" }
    {
    }
};
}

TEST_SUITE("engine::useDevelopmentProject")
{
    TEST_CASE("keeps save games in the project and the pipeline cache in the build tree")
    {
        const EmptyProject project;
        AppDesc desc{ .project = project.path() };
        REQUIRE(useDevelopmentProject(desc, nullptr).has_value());
        CHECK(desc.saveFolder == paths::saved(project.path()));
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
        const EmptyProject project;
        AppDesc desc{ .pipelineCacheFolder = "named/pipelines", .project = project.path(), .saveFolder = "named/saves" };
        REQUIRE(useDevelopmentProject(desc, nullptr).has_value());
        CHECK(desc.saveFolder == std::filesystem::path{ "named/saves" });
        CHECK(desc.pipelineCacheFolder == std::filesystem::path{ "named/pipelines" });
    }
}
