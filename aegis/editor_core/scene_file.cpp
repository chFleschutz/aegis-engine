module aegis.editor.core;
import std;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace aegis::editor
{
auto sceneText(world::Registry& registry, const reflect::TypeRegistry& types, std::uint64_t id) -> std::expected<std::string, Error>
{
    const auto scene = serialize::saveScene(registry, types, id);
    if (!scene)
        return makeError(scene.error(), "cannot capture the scene");
    auto text = serialize::writeScene(*scene);
    if (!text)
        return makeError(text.error(), "cannot write the scene");
    return std::move(*text);
}

auto writeSceneFile(world::Registry& registry, const reflect::TypeRegistry& types, std::uint64_t id, const std::filesystem::path& file)
    -> std::expected<FileVersion, Error>
{
    const auto text = sceneText(registry, types, id);
    if (!text)
        return std::unexpected{ text.error() };
    if (auto written = serialize::writeFileAtomically(file, *text); !written)
        return makeError(written.error(), "cannot save the scene");
    return fileVersion(*text);
}

auto readSceneText(const std::filesystem::path& file) -> std::expected<std::string, Error>
{
    std::ifstream stream{ file, std::ios::binary };
    if (!stream)
        return makeError(ErrorCode::FileFailed, std::format("cannot open '{}'", file.string()));
    std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
    if (stream.bad())
        return makeError(ErrorCode::FileFailed, std::format("cannot read '{}'", file.string()));
    return text;
}

auto fileVersion(std::string_view text) -> FileVersion
{
    return { .size = text.size(), .hash = std::hash<std::string_view>{}(text) };
}

auto readFileVersion(const std::filesystem::path& file) -> std::optional<FileVersion>
{
    const auto text = readSceneText(file);
    return text ? std::optional{ fileVersion(*text) } : std::nullopt;
}

auto sceneFilePath(std::string_view typed) -> std::expected<std::string, Error>
{
    const auto first = typed.find_first_not_of(" \t");
    if (first == std::string_view::npos)
        return makeError(ErrorCode::InvalidPath, "no file name");
    std::string path{ typed.substr(first, typed.find_last_not_of(" \t") - first + 1) };
    std::ranges::replace(path, '\\', '/');
    // A drive letter on any platform: the project must open on Windows too, where ':' names no file
    if (path.starts_with('/') || path.contains(':'))
        return makeError(ErrorCode::InvalidPath, std::format("'{}' is not a path in the content folder", path));
    if (path.ends_with('/'))
        return makeError(ErrorCode::InvalidPath, std::format("'{}' names a folder", path));
    for (const auto part : std::views::split(path, '/'))
    {
        const std::string_view name{ part.begin(), part.end() };
        if (name.empty() || name == ".")
            return makeError(ErrorCode::InvalidPath, std::format("'{}' has an empty folder name", path));
        if (name.starts_with('.'))
            return makeError(ErrorCode::InvalidPath, std::format("'{}' leaves the content folder or names a hidden file", path));
    }
    if (!path.ends_with(".scene"))
        path += ".scene";
    return path;
}
}
