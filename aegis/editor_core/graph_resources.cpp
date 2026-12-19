module aegis.editor.core;
import std;
import :graph_resources;

namespace aegis::editor
{
namespace
{
// The column's value of the row, comparable across rows; none (monostate) when the row has none
using SortKey = std::variant<std::monostate, std::uint64_t, std::string_view>;

auto sortKey(const GraphResourceRow& row, GraphResourceColumn column) -> SortKey
{
    const auto number = [](const auto& value) -> SortKey {
        return value ? SortKey{ static_cast<std::uint64_t>(*value) } : SortKey{};
    };
    switch (column)
    {
    case GraphResourceColumn::Name: return std::string_view{ row.name };
    case GraphResourceColumn::Kind: return std::string_view{ row.kind };
    case GraphResourceColumn::Format: return row.format.empty() ? SortKey{} : SortKey{ std::string_view{ row.format } };
    case GraphResourceColumn::Extent:
        return row.extent ? SortKey{ std::uint64_t{ (*row.extent)[0] } * (*row.extent)[1] } : SortKey{};
    case GraphResourceColumn::Mips: return number(row.mips);
    case GraphResourceColumn::Layers: return number(row.layers);
    case GraphResourceColumn::Lifetime: return std::string_view{ row.lifetime };
    case GraphResourceColumn::Size: return number(row.size);
    }
    return {};
}
}

auto formatMegabytes(std::uint64_t bytes) -> std::string
{
    return std::format("{:.1f} MB", static_cast<double>(bytes) / static_cast<double>(std::uint64_t{ 1 } << 20));
}

void sortGraphResources(std::span<GraphResourceRow> rows, GraphResourceColumn column, bool descending)
{
    // A variant compares by alternative first, so a missing value (monostate) is the smallest
    std::ranges::stable_sort(rows, [&](const GraphResourceRow& a, const GraphResourceRow& b) {
        const auto keyA = sortKey(a, column);
        const auto keyB = sortKey(b, column);
        if (keyA != keyB)
            return descending ? keyB < keyA : keyA < keyB;
        return a.name < b.name;
    });
}

auto graphResourcesSize(std::span<const GraphResourceRow> rows) -> std::uint64_t
{
    std::uint64_t total{ 0 };
    for (const auto& row : rows)
        total += row.size.value_or(0);
    return total;
}

auto groupPassesByScope(std::span<const std::string_view> scopes) -> std::vector<PassGroup>
{
    std::vector<PassGroup> groups;
    for (std::size_t pass = 0; pass < scopes.size(); ++pass)
    {
        auto group = std::ranges::find(groups, scopes[pass], &PassGroup::scope);
        if (group == groups.end())
            group = groups.insert(groups.end(), PassGroup{ .scope = std::string{ scopes[pass] }, .passes = {} });
        group->passes.push_back(pass);
    }
    return groups;
}
}
