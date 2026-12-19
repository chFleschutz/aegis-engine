#include <doctest/doctest.h>

import std;
import aegis.editor.core;

namespace
{
using aegis::editor::formatMegabytes;
using aegis::editor::GraphResourceColumn;
using aegis::editor::GraphResourceRow;
using aegis::editor::groupPassesByScope;
using aegis::editor::sortGraphResources;

auto texture(std::string name, std::uint32_t width, std::uint32_t height, std::uint64_t size) -> GraphResourceRow
{
    return GraphResourceRow{
        .name = std::move(name),
        .kind = "Texture",
        .format = "RGBA16F",
        .extent = std::array{ width, height },
        .mips = 1,
        .layers = 1,
        .lifetime = "Frame",
        .size = size,
    };
}

auto imported(std::string name) -> GraphResourceRow
{
    return GraphResourceRow{ .name = std::move(name), .kind = "Texture", .format = "BGRA8", .lifetime = "Imported" };
}

auto names(std::span<const GraphResourceRow> rows) -> std::vector<std::string>
{
    std::vector<std::string> result;
    for (const auto& row : rows)
        result.push_back(row.name);
    return result;
}
}

TEST_SUITE("editor::graph_resources")
{
    TEST_CASE("formats bytes as megabytes of 2^20 bytes with one decimal")
    {
        CHECK(formatMegabytes(0) == "0.0 MB");
        CHECK(formatMegabytes(std::uint64_t{ 4096 } * 4096 * 4) == "64.0 MB");
        CHECK(formatMegabytes(std::uint64_t{ 3 } << 19) == "1.5 MB");
        CHECK(formatMegabytes(std::uint64_t{ 12 } << 30) == "12288.0 MB");
    }

    TEST_CASE("sorts by size, largest first, with imported resources last")
    {
        std::vector rows{ texture("Small", 8, 8, 256), imported("Swapchain"), texture("Large", 4096, 4096, 64 << 20), texture("Medium", 512, 512, 1 << 20) };
        sortGraphResources(rows, GraphResourceColumn::Size, true);
        CHECK(names(rows) == std::vector<std::string>{ "Large", "Medium", "Small", "Swapchain" });
        sortGraphResources(rows, GraphResourceColumn::Size, false);
        CHECK(names(rows) == std::vector<std::string>{ "Swapchain", "Small", "Medium", "Large" });
    }

    TEST_CASE("sorts an extent by its pixel count and ties by name")
    {
        std::vector rows{ texture("B", 100, 1, 0), texture("Wide", 1000, 2, 0), texture("A", 1, 100, 0), texture("Tall", 10, 1000, 0) };
        sortGraphResources(rows, GraphResourceColumn::Extent, true);
        CHECK(names(rows) == std::vector<std::string>{ "Tall", "Wide", "A", "B" });
    }

    TEST_CASE("sorts text columns in byte order")
    {
        std::vector rows{ texture("View/Normal", 1, 1, 0), texture("Final", 1, 1, 0), texture("View/Albedo", 1, 1, 0) };
        rows[0].lifetime = "Persistent";
        rows[2].lifetime = "History";
        sortGraphResources(rows, GraphResourceColumn::Name, false);
        CHECK(names(rows) == std::vector<std::string>{ "Final", "View/Albedo", "View/Normal" });
        sortGraphResources(rows, GraphResourceColumn::Lifetime, false);
        CHECK(names(rows) == std::vector<std::string>{ "Final", "View/Albedo", "View/Normal" });
        sortGraphResources(rows, GraphResourceColumn::Lifetime, true);
        CHECK(names(rows) == std::vector<std::string>{ "View/Normal", "View/Albedo", "Final" });
    }

    TEST_CASE("adds up the sizes of the rows that have one")
    {
        const std::vector rows{ texture("A", 1, 1, 100), imported("Swapchain"), texture("B", 1, 1, 23) };
        CHECK(aegis::editor::graphResourcesSize(rows) == 123);
        CHECK(aegis::editor::graphResourcesSize({}) == 0);
    }

    TEST_CASE("groups passes by scope in the order of each group's first pass")
    {
        const std::vector<std::string_view> scopes{ "", "Main", "Main", "Shadow0", "Main", "", "Shadow0" };
        const auto groups = groupPassesByScope(scopes);
        REQUIRE(groups.size() == 3);
        CHECK(groups[0].scope.empty());
        CHECK(groups[0].passes == std::vector<std::size_t>{ 0, 5 });
        CHECK(groups[1].scope == "Main");
        CHECK(groups[1].passes == std::vector<std::size_t>{ 1, 2, 4 });
        CHECK(groups[2].scope == "Shadow0");
        CHECK(groups[2].passes == std::vector<std::size_t>{ 3, 6 });
        CHECK(groupPassesByScope({}).empty());
    }
}
