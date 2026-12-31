#include <doctest/doctest.h>

import std;
import aegis.editor;
import aegis.engine;

namespace
{
using aegis::ShellOption;
using aegis::editor::parseOptions;

auto flag(const char* name) -> ShellOption
{
    return { .name = name, .value = std::nullopt };
}

auto valued(const char* name, const char* value) -> ShellOption
{
    return { .name = name, .value = value };
}

auto parse(std::initializer_list<ShellOption> options)
{
    const std::vector<ShellOption> list{ options };
    return parseOptions(list);
}
}

TEST_SUITE("editor::parseOptions")
{
    TEST_CASE("starts with none of the options")
    {
        const auto options = parse({});
        REQUIRE(options.has_value());
        CHECK_FALSE(options->allPanels);
        CHECK(options->panels.empty());
        CHECK(options->select.empty());
        CHECK_FALSE(options->play);
        CHECK_FALSE(options->stopAfter);
        CHECK_FALSE(options->fullViewport);
        CHECK_FALSE(options->fold);
        CHECK_FALSE(options->checkStats);
        CHECK_FALSE(options->checkGraph);
        CHECK(options->editUi.empty());
        CHECK_FALSE(options->editSkeleton);
        CHECK(options->editAsset.empty());
        CHECK_FALSE(options->editAssetId);
        CHECK(options->inspect.empty());
        CHECK_FALSE(options->noTimings);
    }

    TEST_CASE("reads every editor option")
    {
        const auto options = parse({ valued("--editor-panels", "all"), valued("--editor-select", "Helmet"), flag("--editor-play"),
            valued("--editor-stop", "10"), flag("--editor-full-viewport"), flag("--editor-fold"), flag("--editor-check-stats"),
            flag("--editor-check-graph"), valued("--editor-edit-ui", "ui/hud.ui"), valued("--editor-edit-skeleton", "35e129819b99264f"),
            valued("--editor-edit-asset", "materials/brushed_metal.material"), valued("--editor-inspect", "Main/Normal"), flag("--editor-no-timings") });
        REQUIRE(options.has_value());
        CHECK(options->allPanels);
        CHECK(options->select == "Helmet");
        CHECK(options->play);
        CHECK(options->stopAfter == std::optional{ 10 });
        CHECK(options->fullViewport);
        CHECK(options->fold);
        CHECK(options->checkStats);
        CHECK(options->checkGraph);
        CHECK(options->editUi == "ui/hud.ui");
        CHECK(options->editSkeleton == std::optional<std::uint64_t>{ 0x35e129819b99264f });
        CHECK(options->editAsset == "materials/brushed_metal.material");
        CHECK_FALSE(options->editAssetId);
        CHECK(options->inspect == "Main/Normal");
        CHECK(options->noTimings);
    }

    TEST_CASE("--editor-edit-asset takes a path or an asset ID, the last one given")
    {
        const auto byId = parse({ valued("--editor-edit-asset", "materials/textures/painting.png"), valued("--editor-edit-asset", "35e129819b99264f") });
        REQUIRE(byId.has_value());
        CHECK(byId->editAsset == "35e129819b99264f");
        CHECK(byId->editAssetId == std::optional<std::uint64_t>{ 0x35e129819b99264f });

        const auto byPath = parse({ valued("--editor-edit-asset", "35e129819b99264f"), valued("--editor-edit-asset", "materials/textures/painting.png") });
        REQUIRE(byPath.has_value());
        CHECK(byPath->editAsset == "materials/textures/painting.png");
        CHECK_FALSE(byPath->editAssetId);
    }

    TEST_CASE("reads the panels --editor-panels names")
    {
        const auto list = parse({ valued("--editor-panels", "Statistics,Profiler,Renderer") });
        REQUIRE(list.has_value());
        CHECK_FALSE(list->allPanels);
        CHECK(list->panels == std::vector<std::string>{ "Statistics", "Profiler", "Renderer" });

        const auto one = parse({ valued("--editor-panels", "Renderer") });
        REQUIRE(one.has_value());
        CHECK(one->panels == std::vector<std::string>{ "Renderer" });
    }

    TEST_CASE("reads all as every panel and not as a panel name")
    {
        const auto options = parse({ valued("--editor-panels", "all") });
        REQUIRE(options.has_value());
        CHECK(options->allPanels);
        CHECK(options->panels.empty());
    }

    TEST_CASE("keeps the last --editor-panels")
    {
        const auto named = parse({ valued("--editor-panels", "all"), valued("--editor-panels", "Profiler") });
        REQUIRE(named.has_value());
        CHECK_FALSE(named->allPanels);
        CHECK(named->panels == std::vector<std::string>{ "Profiler" });

        const auto all = parse({ valued("--editor-panels", "Profiler"), valued("--editor-panels", "all") });
        REQUIRE(all.has_value());
        CHECK(all->allPanels);
        CHECK(all->panels.empty());
    }

    TEST_CASE("rejects an empty panel name in the list")
    {
        for (const char* names : { "", ",", "Statistics,", ",Statistics", "Statistics,,Profiler" })
        {
            const auto options = parse({ valued("--editor-panels", names) });
            REQUIRE_FALSE(options.has_value());
            CHECK(options.error().code == aegis::EngineErrorCode::InvalidArguments);
            CHECK(options.error().message.contains("--editor-panels"));
        }
    }

    TEST_CASE("rejects an unknown option by name")
    {
        const auto options = parse({ flag("--editor-play"), flag("--bogus") });
        REQUIRE_FALSE(options.has_value());
        CHECK(options.error().code == aegis::EngineErrorCode::InvalidArguments);
        CHECK(options.error().message.contains("--bogus"));
    }

    TEST_CASE("rejects a missing or wrong value")
    {
        CHECK_FALSE(parse({ flag("--editor-select") }).has_value());
        CHECK_FALSE(parse({ flag("--editor-panels") }).has_value());
        CHECK_FALSE(parse({ flag("--editor-edit-ui") }).has_value());
        CHECK_FALSE(parse({ flag("--editor-edit-skeleton") }).has_value());
        // An asset ID is 16 lowercase hex digits, not a path
        for (const char* id : { "", "models/fox/Fox.gltf", "35E129819B99264F", "35e129819b99264", "0000000000000000" })
            CHECK_FALSE(parse({ valued("--editor-edit-skeleton", id) }).has_value());
        CHECK_FALSE(parse({ flag("--editor-edit-asset") }).has_value());
        CHECK_FALSE(parse({ valued("--editor-edit-asset", "") }).has_value());
        CHECK_FALSE(parse({ flag("--editor-inspect") }).has_value());
        CHECK_FALSE(parse({ valued("--editor-inspect", "") }).has_value());
    }

    TEST_CASE("rejects a frame count that is no whole number of at least 1")
    {
        CHECK_FALSE(parse({ flag("--editor-stop") }).has_value());
        for (const char* frames : { "0", "-3", "ten", "10x", "" })
            CHECK_FALSE(parse({ valued("--editor-stop", frames) }).has_value());
    }

    TEST_CASE("rejects a value on a flag")
    {
        CHECK_FALSE(parse({ valued("--editor-play", "now") }).has_value());
        CHECK_FALSE(parse({ valued("--editor-fold", "x") }).has_value());
    }
}
