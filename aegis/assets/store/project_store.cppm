export module aegis.assets.store:project_store;
import std;
import :asset_database;
import :asset_store;
import :import_cache;
import :importer;
import aegis.assets.data;
import aegis.core;

export namespace aegis::assets
{
/// @brief The development store: the AssetDatabase of a project's content and the engine content, and the
///        ImportCache, which imports a source on a miss. It behaves as the two did on their own: it scans the roots,
///        writes the missing sidecars and keeps the index and the import cache's entries. The editor's operations (a
///        rescan, adding a file or a model's new parts, writing a sidecar, the files a model's import read) are its
///        own, not the AssetStore's: a shipped game's store has none.
class ProjectStore final : public AssetStore
{
public:
    struct Desc
    {
        /// @brief The roots (AssetStore::projectRoot, then AssetStore::engineRoot), the index and whether missing
        ///        sidecars are written.
        AssetDatabase::ScanDesc scan;
        /// @brief The import cache's folder (`<project>/.aegis/cache/imported`); empty for none, which always imports.
        std::filesystem::path importCache;
        /// @brief Deletes the import cache's old entries once, at open (ImportCache::evict).
        bool evict{ false };
        /// @brief What imports a source on an import cache miss (assets::importer() from aegis.assets.importers); it
        ///        outlives the store. Null for none: a load the import cache misses fails (`--dump-asset`'s read-only
        ///        store).
        const Importer* importer{ nullptr };
    };

    /// @brief Scans the roots of 'desc' and opens its import cache.
    /// @return The errors of AssetDatabase::scan.
    [[nodiscard]] static auto open(Desc desc) -> std::expected<std::unique_ptr<ProjectStore>, Error>;

    [[nodiscard]] auto find(AssetId id) const -> const AssetEntry* override;
    [[nodiscard]] auto find(std::size_t root, std::string_view path, std::string_view key = {}) const -> std::optional<AssetId> override;
    [[nodiscard]] auto entries() const -> std::span<const AssetEntry> override;

    [[nodiscard]] auto loadModel(const AssetEntry& entry, core::JobSystem* jobs) const -> std::expected<ModelLoad, Error> override;
    /// @brief Read from the source by the importer (Importer::modelImages), so it holds for an import not cached yet.
    /// @return ErrorCode::UnsupportedFormat without an importer, or the errors of Importer::modelImages.
    [[nodiscard]] auto modelImages(const AssetEntry& entry) const -> std::expected<std::vector<std::string>, Error> override;
    [[nodiscard]] auto loadTexture(const AssetEntry& entry, const TextureImport& import) const -> std::expected<TextureLoad, Error> override;
    [[nodiscard]] auto loadEmbeddedTexture(std::span<const std::byte> encoded, const TextureImport& import, const ImageData* decoded) const
        -> std::expected<TextureLoad, Error> override;
    [[nodiscard]] auto loadAudio(const AssetEntry& entry) const -> std::expected<AudioLoad, Error> override;
    /// @return ErrorCode::FileNotFound if the file cannot be read.
    [[nodiscard]] auto read(const AssetEntry& entry) const -> std::expected<std::string, Error> override;
    [[nodiscard]] auto sidecar(const AssetEntry& entry) const -> std::optional<std::string> override;

    /// @brief The index of the project's files: the editor's view of the project, and what a rescan updates.
    [[nodiscard]] auto database() const -> const AssetDatabase& { return m_database; }
    [[nodiscard]] auto database() -> AssetDatabase& { return m_database; }
    [[nodiscard]] auto importCache() const -> const ImportCache& { return m_importCache; }

    /// @brief The file of 'entry' on disk.
    [[nodiscard]] auto absolutePath(const AssetEntry& entry) const -> std::filesystem::path;

    /// @brief Whether the root of 'entry' is read-only (the engine content), so its sidecars are never written.
    [[nodiscard]] auto readOnly(const AssetEntry& entry) const -> bool;

    /// @brief Writes 'sidecar' as the sidecar of the foreign file 'entry' and reads the file into the database again,
    ///        so a rescan does not take the write for a change of the source. The sidecar is replaced as a whole
    ///        (core::writeFileAtomically), so a write that fails leaves the one on disk as it was; a read-only one is
    ///        not replaced. 'entry' must not be one of the database's entries, which this moves.
    /// @return ErrorCode::FileNotFound if the sidecar cannot be written, or the errors of AssetDatabase::addFile.
    [[nodiscard]] auto writeSidecar(const AssetEntry& entry, const Sidecar& sidecar) -> std::expected<void, Error>;

    /// @brief The files the import of the model file 'entry' read besides it (ImportCache::dependencies).
    [[nodiscard]] auto dependencies(const AssetEntry& entry) const -> std::expected<std::vector<std::string>, Error>;

    /// @brief The import cache entry of the asset 'id' as text (`--dump-asset`): a texture or environment file's
    ///        texture entry (ImportCache::dumpTexture), a model file's entry, or one of its meshes or embedded textures
    ///        in detail (ImportCache::dump).
    /// @return ErrorCode::InvalidArgument for an unknown ID or an asset the import cache does not keep, or the errors
    ///         of the dump.
    [[nodiscard]] auto dump(AssetId id) const -> std::expected<std::string, Error>;

private:
    ProjectStore(AssetDatabase database, ImportCache importCache, const Importer* importer);

    AssetDatabase m_database;
    ImportCache m_importCache;
    const Importer* m_importer; // Null for none (Desc::importer)
    // The roots' folders, fixed at open: the loads read them on workers while the main thread changes the database
    std::vector<std::filesystem::path> m_roots;
};
}
