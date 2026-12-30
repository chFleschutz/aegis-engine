// aegis.engine:save_folder: which file in the save folder (AppDesc::saveFolder) holds what, and how one is replaced.
// An implementation partition: the engine's own, kept out of what games import, so a change to it rebuilds only the engine.
module aegis.engine:save_folder;

import std;
import aegis.game;
import aegis.reflect;
import aegis.serialize;

namespace aegis
{
/// @brief Writes what a file writer of aegis.serialize gave to 'file' in the save folder, which it creates if needed.
/// @return Why it can't, with the file as it was.
[[nodiscard]] auto writeSaveFile(const std::filesystem::path& file, const std::expected<std::string, serialize::Error>& text)
    -> std::expected<void, std::string>;

/// @brief The file in 'folder' of the player data named 'name': `<name>.json`.
[[nodiscard]] auto playerDataFile(const std::filesystem::path& folder, std::string_view name) -> std::filesystem::path;

/// @brief The file in 'folder' of the player's input bindings: `input.json` (scripting::inputBindingsFileName).
[[nodiscard]] auto inputBindingsFile(const std::filesystem::path& folder) -> std::filesystem::path;

/// @brief Whether 'file' is there. Something that can't be looked at counts: reading it says why.
[[nodiscard]] auto fileExists(const std::filesystem::path& file) -> bool;

/// @brief The file in 'folder' the player data 'type' is read from: the one of its name, else of an earlier name; none
///        if the player has none.
[[nodiscard]] auto findPlayerDataFile(const std::filesystem::path& folder, const reflect::TypeInfo& type) -> std::optional<std::filesystem::path>;

/// @brief The file of the save slot 'slot' (checked) in the save folder 'folder': `<slot>.save`.
/// @return EngineErrorCode::SaveGameFailed for a bad slot name (scripting::checkSlotName), else for an empty 'folder':
///         the run has no save folder.
[[nodiscard]] auto saveGameFile(const std::filesystem::path& folder, std::string_view slot) -> std::expected<std::filesystem::path, EngineError>;
}
