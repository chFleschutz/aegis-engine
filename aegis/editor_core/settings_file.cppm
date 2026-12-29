// aegis.editor.core:settings_file: the editor's settings files (the preferences, the recent scenes, the recent
// picks) as text. Each of them parses and writes its own JSON; this reads and writes the file around it.
// An implementation partition: aegis.editor.core's own, kept out of what its importers see.
module aegis.editor.core:settings_file;
import std;
import :error;

namespace aegis::editor
{
// The text of `file`, unchanged; nothing for a file that does not exist, which is no error: its reader starts from
// the defaults. FileFailed "cannot open '<file>'" for one that exists and cannot be opened, or cannot be read to its
// end.
[[nodiscard]] auto readSettingsText(const std::filesystem::path& file) -> std::expected<std::optional<std::string>, Error>;

// Writes `text` and a line end to `file`, creating its folder first. In place: a failed write can leave a part of
// the file.
[[nodiscard]] auto writeSettingsText(const std::filesystem::path& file, std::string_view text) -> std::expected<void, Error>;
}
