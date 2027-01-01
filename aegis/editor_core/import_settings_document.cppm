export module aegis.editor.core:import_settings_document;
import std;
import aegis.assets.data;

export namespace aegis::editor
{
/// @brief An import setting the texture and model editors edit.
enum class ImportSetting
{
    Srgb,        ///< A texture's color space (assets::ImportSettings::srgb): sRGB, linear, or none for the default
    StrictNames, ///< A model file's assets::ImportSettings::strictNames: on, or none, which is off
};

/// @brief The import settings of a foreign file the editor edits (the texture and the model editor), as they are now and
///        as they were last read or saved: a texture's color space, a model's strict names and the color space of each
///        texture embedded in it. The file's sidecar keeps them; the other settings in it stay as they are.
class ImportSettingsDocument
{
public:
    /// @param file The file's main asset ID.
    /// @param path The file's path in its asset root, with '/' (for titles).
    /// @param sidecar The file's sidecar, as read.
    ImportSettingsDocument(std::uint64_t file, std::string path, const assets::Sidecar& sidecar);

    /// @brief The file's main asset ID.
    [[nodiscard]] auto asset() const -> std::uint64_t { return m_asset; }
    [[nodiscard]] auto path() const -> const std::string& { return m_path; }
    /// @brief The file moved with its sidecar.
    void setPath(std::string path) { m_path = std::move(path); }
    /// @brief The file's name without its folder ("painting.png").
    [[nodiscard]] auto fileName() const -> std::string_view;
    /// @brief The sidecar Save writes, without its folder ("painting.png.meta").
    [[nodiscard]] auto sidecarName() const -> std::string;

    /// @brief The value of 'setting' of the file (an empty 'part') or of the texture embedded under the sub-asset key
    ///        'part'; none for the default.
    [[nodiscard]] auto value(std::string_view part, ImportSetting setting) const -> std::optional<bool>;
    /// @brief Changes a setting; none is back to the default.
    /// @return Whether it changed.
    auto set(std::string_view part, ImportSetting setting, std::optional<bool> value) -> bool;

    /// @brief Whether a setting differs from the one last read or saved. Never for a removed file.
    [[nodiscard]] auto dirty() const -> bool;
    /// @brief Whether a setting of the part 'part' (the file's own for an empty key) does.
    [[nodiscard]] auto dirty(std::string_view part) const -> bool;
    /// @brief The file's sidecar is 'sidecar' now, because it changed on disk or Save wrote it: its settings are the saved
    ///        ones from now on. An edited setting keeps its edit (which Save writes over the change), the others
    ///        follow. A removed file that came back is as it was read.
    /// @return Whether the settings changed on disk under unsaved edits, which are kept; not after a save, which leaves
    ///         none.
    auto reload(const assets::Sidecar& sidecar) -> bool;
    /// @brief Back to the settings last read or saved (the unsaved-changes prompt's Don't Save).
    void revert() { m_values = m_saved; }

    /// @brief The file is gone: the document is read-only from now on and its unsaved edits are dropped, until a reload
    ///        brings the file back.
    /// @return Whether unsaved edits were dropped.
    auto markRemoved() -> bool;
    [[nodiscard]] auto removed() const -> bool { return m_removed; }

    /// @brief Why the settings can't be edited here, for the editor's note: the engine content's, or a sidecar on disk
    ///        that is not in the written form (a write would drop what assets::writeSidecar leaves out). Empty if
    ///        they can.
    [[nodiscard]] auto readOnlyReason() const -> const std::string& { return m_readOnlyReason; }
    void setReadOnlyReason(std::string reason) { m_readOnlyReason = std::move(reason); }
    /// @brief Whether the settings may be edited: the file is there, with no read-only reason.
    [[nodiscard]] auto editable() const -> bool { return !m_removed && m_readOnlyReason.empty(); }

    /// @brief Gives 'sidecar' (the file's, as read before a save) the edited settings, and leaves everything else in it as
    ///        it is. A part whose settings are all the defaults again has no entry in Sidecar::partSettings.
    void writeTo(assets::Sidecar& sidecar) const;

private:
    // A setting of a part, or of the file for an empty key
    struct Key
    {
        std::string part;
        ImportSetting setting;

        auto operator<=>(const Key&) const = default;
    };
    using Values = std::map<Key, bool>; // Without the settings at their default

    static auto readValues(const assets::Sidecar& sidecar) -> Values;
    static auto valueIn(const Values& values, const Key& key) -> std::optional<bool>;
    // The settings that differ from the saved ones
    [[nodiscard]] auto edited() const -> std::vector<Key>;

    std::uint64_t m_asset;
    std::string m_path;
    Values m_values;
    Values m_saved;
    std::string m_readOnlyReason;
    bool m_removed{ false };
};

/// @brief The foreign files whose import settings the editor has opened in this session, each with its edits, by the file's
///        asset ID: the window of a texture embedded in a model edits the model's document. They outlive the scenes, as a
///        file belongs to the project, and their edits stay until they are saved or discarded.
class ImportSettingsDocuments
{
public:
    /// @brief Adds the file 'file' with the settings its 'sidecar' has, or returns the one opened before, which keeps its
    ///        edits.
    auto open(std::uint64_t file, std::string path, const assets::Sidecar& sidecar) -> ImportSettingsDocument&;
    /// @return Null if 'file' was not opened.
    [[nodiscard]] auto find(std::uint64_t file) -> ImportSettingsDocument*;
    [[nodiscard]] auto find(std::uint64_t file) const -> const ImportSettingsDocument*;
    /// @brief Every opened file, by asset ID.
    [[nodiscard]] auto all() -> std::vector<ImportSettingsDocument*>;

    /// @brief Whether any file has unsaved settings (ImportSettingsDocument::dirty).
    [[nodiscard]] auto dirty() const -> bool;
    /// @brief The files with unsaved settings, by asset ID.
    [[nodiscard]] auto unsaved() -> std::vector<ImportSettingsDocument*>;
    [[nodiscard]] auto unsaved() const -> std::vector<const ImportSettingsDocument*>;
    /// @brief Reverts every file's settings (ImportSettingsDocument::revert).
    void revert();

private:
    std::map<std::uint64_t, ImportSettingsDocument> m_documents;
};
}
