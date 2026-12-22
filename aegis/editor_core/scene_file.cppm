export module aegis.editor.core:scene_file;
import std;
import aegis.reflect;
import aegis.world;
import :error;

export namespace aegis::editor
{
/// @brief The scene file of every entity of 'registry' as the scene 'id' (serialize::saveScene, then
///        serialize::writeScene): the same world gives the same bytes. 'registry' is only read.
[[nodiscard]] auto sceneText(world::Registry& registry, const reflect::TypeRegistry& types, std::uint64_t id)
    -> std::expected<std::string, Error>;

/// @brief The contents a file had, to tell whether it changed since: not its time, which a checkout of the same contents
///        changes too.
struct FileVersion
{
    std::size_t size{ 0 };
    std::size_t hash{ 0 }; ///< std::hash of the bytes, so only for this run

    [[nodiscard]] auto operator==(const FileVersion&) const -> bool = default;
};

/// @brief The version of a file that holds 'text'.
[[nodiscard]] auto fileVersion(std::string_view text) -> FileVersion;
/// @brief The version 'file' has now; none if it cannot be read.
[[nodiscard]] auto readFileVersion(const std::filesystem::path& file) -> std::optional<FileVersion>;

/// @brief The text of the scene file 'file'.
[[nodiscard]] auto readSceneText(const std::filesystem::path& file) -> std::expected<std::string, Error>;

/// @brief Writes the scene file of 'registry' (sceneText) to 'file', replacing it atomically
///        (serialize::writeFileAtomically, whose error is the cause of a SerializeFailed).
/// @return The version it wrote
[[nodiscard]] auto writeSceneFile(world::Registry& registry, const reflect::TypeRegistry& types, std::uint64_t id,
    const std::filesystem::path& file) -> std::expected<FileVersion, Error>;

/// @brief The path in the content folder that Save As writes for 'typed' (what the user entered): trimmed, with '/'
///        separators and ".scene" appended when it has another extension or none ("levels\one" is
///        "levels/one.scene").
/// @return An error for an empty or absolute path (a drive letter or any ':' too, on every platform), one that leaves the content folder (".."), or a dot-file or
///         dot-folder (the scan skips those).
[[nodiscard]] auto sceneFilePath(std::string_view typed) -> std::expected<std::string, Error>;
}
