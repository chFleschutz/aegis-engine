module;

#include <glaze/glaze.hpp>

module aegis.editor.core;
import std;
import :settings_file;

namespace aegis::editor
{
namespace
{
constexpr glz::opts readOptions{ .comments = true, .error_on_unknown_keys = false };
// Two-space indentation (glaze defaults to three).
struct WriteOptions : glz::opts
{
    std::uint8_t indentation_width = 2;
};
constexpr WriteOptions writeOptions{ { .prettify = true } };
}

void RecentScenes::add(std::string_view path)
{
    std::erase(paths, path);
    paths.insert(paths.begin(), std::string{ path });
    if (paths.size() > limit)
        paths.resize(limit);
}

auto RecentScenes::prune(const std::function<bool(std::string_view path)>& exists) -> bool
{
    return std::erase_if(paths, [&exists](const std::string& path) { return !exists(path); }) > 0;
}

auto recentScenesPath(const std::filesystem::path& project) -> std::filesystem::path
{
    return project / ".aegis" / "editor" / "recent_scenes.json";
}

auto loadRecentScenes(const std::filesystem::path& file) -> std::expected<RecentScenes, Error>
{
    const auto text = readSettingsText(file);
    if (!text)
        return std::unexpected{ text.error() };
    if (!*text)
        return RecentScenes{};

    RecentScenes read;
    if (const auto parsed = glz::read<readOptions>(read, **text); parsed)
        return makeError(ErrorCode::JsonFailed, std::format("'{}': {}", file.string(), glz::format_error(parsed, **text)));
    // A hand-edited file: added from the oldest, so the order stays and the limit and duplicates hold
    RecentScenes scenes;
    for (const auto& path : read.paths | std::views::reverse)
        scenes.add(path);
    return scenes;
}

auto saveRecentScenes(const RecentScenes& scenes, const std::filesystem::path& file) -> std::expected<void, Error>
{
    std::string text;
    if (const auto written = glz::write<writeOptions>(scenes, text); written)
        return makeError(ErrorCode::JsonFailed, std::format("cannot serialize the recent scenes: {}", glz::format_error(written, text)));
    return writeSettingsText(file, text);
}
}
