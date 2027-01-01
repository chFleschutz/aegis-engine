module aegis.editor:import_settings;
import std;
import aegis.editor.core;
import aegis.engine;

// The Import Settings section of the asset editors of a foreign file and of a texture embedded in one: it edits the file's
// ImportSettingsDocument, which Save writes to the file's sidecar (EditorSession::save).
namespace aegis::editor
{
/// @brief The import settings of the foreign file 'file' (its main asset ID): the document opened before, with its edits,
///        or a new one read from the file's sidecar. Null for a file that is not in the project or has no sidecar.
[[nodiscard]] auto openImportSettings(EditorContext& editor, FrameContext& frame, std::uint64_t file) -> ImportSettingsDocument*;

/// @brief Opens the section: its header, why the settings can't be edited or that Save reimports the file while there are
///        unsaved changes, and a table of a label and a value column for the rows.
/// @return Whether it is open; only then draw the rows and call endImportSettings.
[[nodiscard]] auto beginImportSettings(const ImportSettingsDocument& document) -> bool;
void endImportSettings();

/// @brief Starts a row: its label, in the accent color for a setting that is 'set' (not the default), with 'tooltip'. The
///        next item is the value.
void importSettingLabel(const std::string& label, const std::string& tooltip, bool set);

/// @brief A row that picks the color space of the file (an empty 'part') or of the texture embedded in it under the
///        sub-asset key 'part': Default, sRGB or Linear.
void drawColorSpaceRow(EditorContext& editor, const ImportSettingsDocument& document, const std::string& part, const std::string& label,
    const std::string& tooltip);

/// @brief Changes a setting of 'document' as one undo entry (changeImportSetting); one that is refused is logged.
void editImportSetting(EditorContext& editor, const ImportSettingsDocument& document, std::string_view part, ImportSetting setting,
    std::optional<bool> value);
}
