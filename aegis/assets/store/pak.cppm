export module aegis.assets.data:pak;
import std;
import :asset_database;
import :asset_id;
import :asset_store;
import :error;
import :image_data;
import aegis.core;

// The pak (docs/asset-system.md, "Finding an asset by ID", Shipping): one file that holds a shipped game's cooked
// assets, and the store that reads it. Little-endian, uncompressed:
//
//   header        {magic "AEGP", version, entry count, path count, blob count, table offsets}
//   entry table   {id, type, root, path, key, sidecar, first blob, blob count}, sorted by ID
//   path table    {root, path, key} -> {id, blob}, sorted, so AssetLibrary::find and id work as with the project;
//                 the named blobs (project.aegis) sit in it under root `meta`, with a blob and no ID
//   blob table    {offset, size}
//   string block  each string its length (32 bits), then its bytes; the tables name strings by their offset
//   blobs         each starting at a multiple of 16 bytes, in the order they were added
//
// A blob is what an import cache entry holds (see :import_cache): a texture's KTX2 texture blob, an audio clip's
// bytes, a native file's bytes, and a model file's model entry (`model.json`) followed by the files it names in
// modelEntryFiles' order, an embedded image's file holding its texture blob instead of its encoded bytes. A model's
// parts have entries without blobs: they load with their model file.

export namespace aegis::assets
{
/// @brief The version of the pak's format: bump it when the layout changes, so an old pak is rejected.
inline constexpr std::uint32_t pakVersion{ 1 };

/// @brief Writes cooked assets and named blobs as a pak. Each blob goes to a temporary file, `<pak>.blobs.tmp`, as it is
///        added, so only the tables stay in memory. Refuses a second asset with an ID or a `{root, path, key}` it has,
///        and a second named blob with a name it has.
class PakWriter
{
public:
    /// @brief A writer of the pak 'pak', which stays as it is until write. Clears the temporary files a killed writer
    ///        left; one writer at a time per pak.
    /// @return ErrorCode::FileNotFound if the temporary file cannot be written.
    [[nodiscard]] static auto create(const std::filesystem::path& pak) -> std::expected<PakWriter, Error>;

    /// @brief Deletes the temporary file, if write has not.
    ~PakWriter();
    PakWriter(PakWriter&&) noexcept;
    auto operator=(PakWriter&&) noexcept -> PakWriter&;

    /// @brief Adds the asset 'entry' (its settings are not kept: a pak reads them from the sidecar) with its blobs:
    ///        one for a texture or environment file (its texture blob), an audio file (its bytes) or a native file
    ///        (its bytes); a model file's, see addModel; none for a part of a model file. 'sidecar' is the text of
    ///        a foreign file's sidecar, kept with its main entry ("" for none).
    /// @return ErrorCode::InvalidArgument for an invalid ID, a root other than the project's or the engine's, a
    ///         duplicate ID or path, a sidecar on a part, or a pak already written; the errors of parseSidecar for a
    ///         sidecar it cannot read; ErrorCode::FileNotFound if a blob cannot be written (a full disk), after which
    ///         the pak cannot be written either (failed).
    auto add(const AssetEntry& entry, const std::vector<std::vector<std::byte>>& blobs = {}, std::string sidecar = {}) -> std::expected<void, Error>;

    /// @brief Adds the model file 'entry' with its model entry 'modelEntry' (a `model.json`) and the files it names
    ///        ('files', by name: the mesh blobs and the embedded images' texture blobs), kept in modelEntryFiles'
    ///        order.
    /// @return The errors of add and of modelEntryFiles; ErrorCode::InvalidArgument for a file the entry names that
    ///         'files' lacks.
    auto addModel(const AssetEntry& entry, std::span<const std::byte> modelEntry, const std::map<std::string, std::vector<std::byte>, std::less<>>& files,
        std::string sidecar) -> std::expected<void, Error>;

    /// @brief Adds the blob 'name' outside any root (`project.aegis`).
    /// @return ErrorCode::InvalidArgument for an empty or duplicate name or a pak already written;
    ///         ErrorCode::FileNotFound if the blob cannot be written, as add.
    auto addNamed(std::string name, std::span<const std::byte> bytes) -> std::expected<void, Error>;

    /// @brief Whether a blob could not be written: every later add and write fails too.
    [[nodiscard]] auto failed() const -> bool;

    /// @brief Writes the pak, once: to `<pak>.tmp`, which then replaces the pak. A pak that holds these bytes already
    ///        stays untouched, its write time too. The temporary files are gone after it, failed or not.
    /// @return ErrorCode::FileNotFound if a temporary file cannot be written or the pak cannot be replaced;
    ///         ErrorCode::InvalidArgument for a pak already written.
    auto write() -> std::expected<void, Error>;

private:
    struct Output; // The pak's path and the open temporary file of its blobs

    // Where a blob lies in the temporary file
    struct Blob
    {
        std::uint64_t offset{ 0 };
        std::uint64_t size{ 0 };
    };

    struct Asset
    {
        AssetEntry entry;
        std::string sidecar;
        std::vector<Blob> blobs;
    };

    explicit PakWriter(std::unique_ptr<Output> output);

    [[nodiscard]] auto addBlobs(const AssetEntry& entry, std::span<const std::span<const std::byte>> blobs, std::string sidecar) -> std::expected<void, Error>;
    // Writes 'blobs' to the temporary file
    [[nodiscard]] auto append(std::span<const std::span<const std::byte>> blobs) -> std::expected<std::vector<Blob>, Error>;

    std::unique_ptr<Output> m_output; // None once the pak is written
    std::vector<Asset> m_assets;
    std::map<std::string, Blob, std::less<>> m_named;
    std::set<AssetId> m_ids;
    std::set<std::tuple<std::size_t, std::string, std::string>> m_paths;
};

/// @brief The store of a shipped game: the pak's tables, read once at open, and its blobs, each read on demand with
///        a positioned read of its own (so any worker thread may load). It imports nothing: a load returns what the
///        cook put in the pak, and every load is `cached`.
class PakStore final : public AssetStore
{
public:
    /// @brief Opens the pak 'path' and reads its tables (and its sidecars, for the entries' settings).
    /// @return ErrorCode::FileNotFound if it cannot be read, ErrorCode::DecodeFailed for a wrong magic,
    ///         ErrorCode::UnsupportedFormat for another version, ErrorCode::InvalidData for a truncated pak, an
    ///         offset past the end, a corrupt table or a duplicate ID or path; each with the pak's path and the
    ///         entry.
    [[nodiscard]] static auto open(const std::filesystem::path& path) -> std::expected<std::unique_ptr<PakStore>, Error>;

    [[nodiscard]] auto find(AssetId id) const -> const AssetEntry* override;
    [[nodiscard]] auto find(std::size_t root, std::string_view path, std::string_view key = {}) const -> std::optional<AssetId> override;
    [[nodiscard]] auto entries() const -> std::span<const AssetEntry> override;

    /// @note The embedded images' ModelImage::encoded hold their texture blobs, which loadEmbeddedTexture reads.
    [[nodiscard]] auto loadModel(const AssetEntry& entry, core::JobSystem* jobs) const -> std::expected<ModelLoad, Error> override;
    /// @brief Read from the cooked model's entry (its `model.json`), as loadModel reads it.
    [[nodiscard]] auto modelImages(const AssetEntry& entry) const -> std::expected<std::vector<std::string>, Error> override;
    /// @note 'import' is ignored: the cook made the texture with it.
    [[nodiscard]] auto loadTexture(const AssetEntry& entry, const TextureImport& import) const -> std::expected<TextureLoad, Error> override;
    /// @brief The texture blob 'encoded' (what loadModel put into an embedded image's ModelImage::encoded).
    [[nodiscard]] auto loadEmbeddedTexture(std::span<const std::byte> encoded, const TextureImport& import, const ImageData* decoded) const
        -> std::expected<TextureLoad, Error> override;
    [[nodiscard]] auto loadAudio(const AssetEntry& entry) const -> std::expected<AudioLoad, Error> override;
    [[nodiscard]] auto read(const AssetEntry& entry) const -> std::expected<std::string, Error> override;
    [[nodiscard]] auto sidecar(const AssetEntry& entry) const -> std::optional<std::string> override;

    /// @brief The bytes of the named blob 'name' (PakWriter::addNamed).
    /// @return ErrorCode::FileNotFound if the pak has none, or the errors of a blob's read.
    [[nodiscard]] auto readNamed(std::string_view name) const -> std::expected<std::vector<std::byte>, Error>;

    [[nodiscard]] auto path() const noexcept -> const std::filesystem::path& { return m_path; }

private:
    struct Blob
    {
        std::uint64_t offset{ 0 };
        std::uint64_t size{ 0 };
    };

    // An entry's blobs and sidecar, at its index in m_entries
    struct Record
    {
        std::uint32_t firstBlob{ 0 };
        std::uint32_t blobCount{ 0 };
        std::optional<std::string> sidecar;
    };

    struct PathRow
    {
        std::size_t root{ 0 };
        std::string path;
        std::string key;
        AssetId id;              // The asset's; none for a named blob
        std::uint32_t blob{ 0 }; // A named blob's
    };

    explicit PakStore(std::filesystem::path path);

    [[nodiscard]] auto record(const AssetEntry& entry, std::uint32_t blobs) const -> std::expected<const Record*, Error>;
    // The bytes of 'blob', which belongs to 'owner' (named in errors)
    [[nodiscard]] auto readBlob(std::uint32_t blob, std::string_view owner) const -> std::expected<std::vector<std::byte>, Error>;
    [[nodiscard]] auto findPath(std::size_t root, std::string_view path, std::string_view key) const -> const PathRow*;

    std::filesystem::path m_path;
    std::vector<AssetEntry> m_entries; // Sorted by ID
    std::vector<Record> m_records;
    std::vector<PathRow> m_paths; // Sorted by root, path and key
    std::vector<Blob> m_blobs;
};
}
