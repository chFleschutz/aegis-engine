module aegis.editor.core;
import std;
import aegis.core;
import :settings_file;

namespace aegis::editor
{
namespace
{
// Whether the status of a file failed because its server doesn't answer: the MSVC STL reports such a file as not found
auto networkFailed([[maybe_unused]] const std::error_code& error) -> bool
{
#ifdef _WIN32
    constexpr int badNetPath = 53;     // ERROR_BAD_NETPATH
    constexpr int netNameDeleted = 64; // ERROR_NETNAME_DELETED
    return error.value() == badNetPath || error.value() == netNameDeleted;
#else
    return false;
#endif
}
}

auto readSettingsText(const std::filesystem::path& file) -> std::expected<std::optional<std::string>, Error>
{
    // status rather than exists, which clears the error of a file it takes for missing
    std::error_code error;
    const auto type = std::filesystem::status(file, error).type();
    if (type == std::filesystem::file_type::none || (type == std::filesystem::file_type::not_found && networkFailed(error)))
        return makeError(ErrorCode::FileFailed, std::format("cannot open '{}': {}", file.string(), error.message()));
    if (type == std::filesystem::file_type::not_found)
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

    if (auto written = core::writeFileAtomically(file, std::format("{}\n", text)); !written)
        return makeError(ErrorCode::FileFailed, std::move(written.error()));
    return {};
}
}
