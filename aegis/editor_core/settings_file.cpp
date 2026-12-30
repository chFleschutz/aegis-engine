module aegis.editor.core;
import std;
import aegis.core;
import :settings_file;

namespace aegis::editor
{
auto readSettingsText(const std::filesystem::path& file) -> std::expected<std::optional<std::string>, Error>
{
    std::error_code error;
    if (!std::filesystem::exists(file, error))
        return std::nullopt;

    // One text for a failed open and a failed read (these loads never had a "cannot read"), with the path as it was
    // given, where core's has it with '/'
    auto text = core::readText(file);
    if (!text)
        return makeError(ErrorCode::FileFailed, std::format("cannot open '{}'", file.string()));
    return std::move(*text);
}

auto writeSettingsText(const std::filesystem::path& file, std::string_view text) -> std::expected<void, Error>
{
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
