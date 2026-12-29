export module aegis.serialize:file;
import std;
import :error;

export namespace aegis::serialize
{
/// @brief Writes 'text' to 'file' through a temp file next to it that is renamed over 'file' once written and closed
///        (core::writeFileAtomically). On failure the temp file is removed and 'file' is as it was.
/// @return ErrorCode::FileFailed, with core's cause as its message, when the temp file cannot be written or cannot
///         replace 'file'.
[[nodiscard]] auto writeFileAtomically(const std::filesystem::path& file, std::string_view text) -> std::expected<void, Error>;

/// @brief Writes the text a file writer gave (writeMaterial, say), or returns the writer's error and leaves 'file' as
///        it was. A template, so that plain text doesn't match both overloads.
[[nodiscard]] auto writeFileAtomically(const std::filesystem::path& file, const std::same_as<std::expected<std::string, Error>> auto& text)
    -> std::expected<void, Error>
{
    if (!text)
        return std::unexpected{ text.error() };
    return writeFileAtomically(file, std::string_view{ *text });
}
}
