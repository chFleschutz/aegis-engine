export module aegis.core:file;

import std;

// Whole files: reading one, and replacing one so that a failed write leaves it as it was. An error is the cause as
// text that names the path with '/' ("cannot open 'content/a.scene'"); a module makes its own Error from it with
// makeError(code, cause), so nothing is turned into text twice.
export namespace aegis::core
{
/// @brief The bytes of the file 'path': what the opened file holds, to its end, whatever happens to 'path' meanwhile.
/// @return "cannot open '<path>'" for a file that is missing or cannot be opened, "cannot read '<path>'" for one that
///         cannot be read to its end (a folder, a device error).
[[nodiscard]] auto readFile(const std::filesystem::path& path) -> std::expected<std::vector<std::byte>, std::string>;

/// @brief The bytes of the file 'path' as text, unchanged (no line ending or encoding is converted).
/// @return As readFile.
[[nodiscard]] auto readText(const std::filesystem::path& path) -> std::expected<std::string, std::string>;

/// @brief Writes 'bytes' to 'path' through a temporary file beside it, `.<name>.<random>.tmp`, renamed over 'path'
///        once written and closed: a reader sees the old file or the new one, never a part. The temporary file is a
///        dot-file, which the asset scan skips, and its name is new for each call, so two processes that write one
///        file (parallel tests share a pipeline cache) don't write one temporary file. The folder must exist.
/// @return "cannot write '<path>'" when the temporary file cannot be written, "cannot replace '<path>': <cause>" when
///         it cannot be renamed over 'path'. Either way the temporary file is removed and 'path' is as it was.
[[nodiscard]] auto writeFileAtomically(const std::filesystem::path& path, std::span<const std::byte> bytes) -> std::expected<void, std::string>;

/// @brief writeFileAtomically for text, written unchanged.
[[nodiscard]] auto writeFileAtomically(const std::filesystem::path& path, std::string_view text) -> std::expected<void, std::string>;
}
