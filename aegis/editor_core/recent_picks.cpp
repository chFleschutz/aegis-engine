module;

#include <glaze/glaze.hpp>

module aegis.editor.core;
import std;

namespace aegis::editor
{
// The file's shape: each pick's kind by name, so the file reads as text and survives a reordered enum. Not in the
// anonymous namespace: glaze's reflection needs types with linkage.
struct RecentPickFile
{
    std::string kind;
    std::string key;
};

struct RecentPicksFile
{
    std::vector<RecentPickFile> picks;
};

namespace
{
constexpr glz::opts readOptions{ .comments = true, .error_on_unknown_keys = false };
// Two-space indentation (glaze defaults to three).
struct WriteOptions : glz::opts
{
    std::uint8_t indentation_width = 2;
};
constexpr WriteOptions writeOptions{ { .prettify = true } };

constexpr std::array<std::pair<PaletteKind, std::string_view>, 5> kindNames{ {
    { PaletteKind::Action, "action" },
    { PaletteKind::Panel, "panel" },
    { PaletteKind::Entity, "entity" },
    { PaletteKind::Asset, "asset" },
    { PaletteKind::Scene, "scene" },
} };

auto kindName(PaletteKind kind) -> std::string_view
{
    return std::ranges::find(kindNames, kind, &std::pair<PaletteKind, std::string_view>::first)->second;
}

auto kindNamed(std::string_view name) -> std::optional<PaletteKind>
{
    const auto found = std::ranges::find(kindNames, name, &std::pair<PaletteKind, std::string_view>::second);
    return found != kindNames.end() ? std::optional{ found->first } : std::nullopt;
}
}

void RecentPicks::add(PalettePick pick)
{
    std::erase(picks, pick);
    picks.insert(picks.begin(), std::move(pick));
    if (picks.size() > limit)
        picks.resize(limit);
}

auto recentPicksPath(const std::filesystem::path& project) -> std::filesystem::path
{
    return project / ".aegis" / "editor" / "recent_picks.json";
}

auto loadRecentPicks(const std::filesystem::path& file) -> std::expected<RecentPicks, Error>
{
    std::error_code error;
    if (!std::filesystem::exists(file, error))
        return RecentPicks{};

    std::ifstream stream{ file, std::ios::binary };
    if (!stream)
        return makeError(ErrorCode::FileFailed, std::format("cannot open '{}'", file.string()));
    const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };

    RecentPicksFile read;
    if (const auto parsed = glz::read<readOptions>(read, text); parsed)
        return makeError(ErrorCode::JsonFailed, std::format("'{}': {}", file.string(), glz::format_error(parsed, text)));
    // A hand-edited file: added from the oldest, so the order stays and the limit and duplicates hold
    RecentPicks picks;
    for (const auto& pick : read.picks | std::views::reverse)
    {
        if (const auto kind = kindNamed(pick.kind))
            picks.add({ .kind = *kind, .key = pick.key });
    }
    return picks;
}

auto saveRecentPicks(const RecentPicks& picks, const std::filesystem::path& file) -> std::expected<void, Error>
{
    RecentPicksFile written;
    for (const auto& pick : picks.picks)
        written.picks.push_back({ .kind = std::string{ kindName(pick.kind) }, .key = pick.key });
    std::string text;
    if (const auto failed = glz::write<writeOptions>(written, text); failed)
        return makeError(ErrorCode::JsonFailed, std::format("cannot serialize the recent picks: {}", glz::format_error(failed, text)));

    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (error)
        return makeError(ErrorCode::FileFailed, std::format("cannot create '{}': {}", file.parent_path().string(), error.message()));

    std::ofstream stream{ file, std::ios::binary | std::ios::trunc };
    stream << text << '\n';
    if (!stream)
        return makeError(ErrorCode::FileFailed, std::format("cannot write '{}'", file.string()));
    return {};
}
}
