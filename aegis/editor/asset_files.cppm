export module aegis.editor:asset_files;
import std;
import aegis.editor.core;
import aegis.engine;

export namespace aegis::editor
{
/// @brief Writes 'text' to the file of 'entry', replacing it atomically (serialize::writeFileAtomically). A file of the
///        project's content folder (root 0) is then recorded in the asset database as written (AssetLibrary::addFile,
///        which takes a path in that folder), so the next poll does not take the save for a change; a database that
///        refuses it is a warning, and the file counts as saved.
/// @return SerializeFailed, with the write's error as its cause, if the file could not be written.
[[nodiscard]] auto saveAssetFile(AssetLibrary& library, const assets::AssetEntry& entry, std::string_view text) -> std::expected<void, Error>;

/// @brief Writes 'text' to the new file 'path' of the project's content folder, atomically, and adds it to the asset
///        database (AssetLibrary::addFile). The file's folder must exist. A file the database refuses is removed again.
/// @return The ID of the file's main asset. FileExists, before anything is written, if 'path' is there already;
///         FileFailed if that can't be told; SerializeFailed, with the write's error as its cause, if the file could not
///         be written; AssetFailed if the database refuses the file, whose message says so if the file could not be
///         removed either.
[[nodiscard]] auto createAssetFile(AssetLibrary& library, std::string_view path, std::string_view text) -> std::expected<assets::AssetId, Error>;
}
