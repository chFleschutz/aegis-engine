export module aegis.assets.data:asset_database;
import std;
import :asset_id;
import :error;
import :sidecar;

export namespace aegis::assets
{
/// @brief Where an asset is: its file and, for a part of a foreign file, the sub-asset key.
struct AssetEntry
{
    AssetId id;
    std::size_t root{ 0 };   // Index into AssetDatabase::roots()
    std::string path;        // Of the source (or native) file, relative to the root, with '/'
    std::string key;         // Sub-asset key (see SubAssetKeys); empty for the file's main asset
    std::string type;        // Asset type (`Texture`, `Scene`, ...): from the importer, the key prefix or the header
    ImportSettings settings; // A foreign file's main entry: its sidecar's settings; defaults otherwise

    [[nodiscard]] friend auto operator==(const AssetEntry&, const AssetEntry&) -> bool = default;
};

/// @brief A source file of an asset root: a foreign file with a sidecar, or a native file.
struct SourceFile
{
    std::size_t root{ 0 }; // Index into AssetDatabase::roots()
    std::string path;      // Relative to the root, with '/'

    [[nodiscard]] friend auto operator==(const SourceFile&, const SourceFile&) -> bool = default;
};

/// @brief A source that went from one path to another with its IDs: a foreign file moved with its sidecar, or a native
///        file, whose header carries its ID.
struct SourceMove
{
    SourceFile from;
    SourceFile to;

    [[nodiscard]] friend auto operator==(const SourceMove&, const SourceMove&) -> bool = default;
};

/// @brief The sources a rescan found changed since the scan before it (AssetDatabase::rescan), each list ordered by
///        root and path. A foreign file counts by its source and its sidecar together.
struct SourceChanges
{
    std::vector<SourceFile> changed; // Written since: the source's (or its sidecar's) modification time or size differs
    std::vector<SourceFile> added;   // New since, or back after it was removed
    std::vector<SourceFile> removed; // Gone since: the source (its sidecar may stay, keeping its IDs), or its sidecar too
    /// @brief A removed and an added source with the same main ID, in neither list: its IDs, and so the slots and
    ///        references that name them, stay. A move that also changed the file (its source's or sidecar's
    ///        modification time or size differs) lists its new path in 'changed' too. Ordered by the new path.
    std::vector<SourceMove> moved;
    std::vector<AssetId> gone; // IDs no longer in the database (a removed native file's, a removed sidecar's), sorted
    /// @brief Files that are no asset source (neither a native file nor one with a sidecar, such as a glTF's `.bin`)
    ///        written, added or removed since; the models whose import read one depend on it (see modelsReading).
    std::vector<SourceFile> files;

    [[nodiscard]] auto empty() const noexcept -> bool
    {
        return changed.empty() && added.empty() && removed.empty() && moved.empty() && gone.empty() && files.empty();
    }
};

/// @brief A model file and the files its import read besides it (ImportCache::dependencies, from the import cache's
///        manifest): relative to the model's folder, with '/', as ModelData::dependencies holds them.
struct ModelDependencies
{
    SourceFile model;
    std::vector<std::string> dependencies;
};

/// @brief The models of 'models' whose import read one of 'files' (SourceChanges::files, relative to their roots), in
///        the order of 'models'. A dependency outside the model's root names no file of it.
[[nodiscard]] auto modelsReading(std::span<const SourceFile> files, std::span<const ModelDependencies> models) -> std::vector<SourceFile>;

/// @brief The index of every asset in the project and the engine content: `ID → path (+ key)`, the one place
///        paths exist. Built by scanning the roots for sidecars (`<file>.<ext>.meta`) and native files
///        (`.scene`, `.material`, `.template`, `.ui`, `.theme`, whose header carries the ID).
///        Every entry has an asset type: a foreign file's main entry gets it from the sidecar's importer
///        (see typeOfImporter), a sub-asset from its key prefix and a native file from its header.
/// @note Paths are case-sensitive on every platform: two paths that differ only in case are an error, and so
///       is an ID that two files claim (a copied file brings its IDs along; the editor gives the copy new
///       ones). The index is cached in a file with each file's modification time and size, so a later scan
///       rereads only files that changed.
class AssetDatabase
{
public:
    struct Root
    {
        std::filesystem::path path;
        bool readOnly{ false }; // Engine content
    };

    struct ScanDesc
    {
        std::vector<Root> roots;
        /// @brief Where the index is kept (`<project>/.aegis/index`); empty for none.
        std::filesystem::path indexFile;
        /// @brief Writes a sidecar with new IDs for each foreign file of a writable root that has none (what
        ///        the editor does on import), picking the importer from the extension (see importerFor).
        bool createSidecars{ false };
    };

    /// @brief What a walk of the roots takes (walkDesc): a copy, so it can run on another thread.
    struct WalkDesc
    {
        std::vector<Root> roots;
        std::uint64_t generation{ 0 }; // The database's when the walk was asked for (see generation)
    };

    /// @brief The regular files of the roots as a walk found them (walk), without the dot-files and dot-folders, for
    ///        apply.
    struct Walk
    {
        struct File
        {
            std::string path; // Relative to the root, with '/'
            std::int64_t modified{ 0 };
            std::uint64_t size{ 0 };
        };
        std::vector<std::vector<File>> roots; // Per root, sorted by path
        std::uint64_t generation{ 0 };        // WalkDesc::generation
    };

    /// @brief Extensions of native files, which carry their ID in a `{type, id, version}` header. A `.template`
    ///        names a material template (for now only the engine content's PBR template, built in code), a `.ui` a UI
    ///        document and a `.theme` a UI theme.
    static constexpr std::array nativeExtensions{
        std::string_view{ ".scene" },
        std::string_view{ ".material" },
        std::string_view{ ".template" },
        std::string_view{ ".ui" },
        std::string_view{ ".theme" },
    };

    /// @return ErrorCode::FileNotFound for a missing root, ErrorCode::InvalidData for a duplicate ID, a
    ///         case-only path clash or an unreadable sidecar / header (the message names the file).
    [[nodiscard]] static auto scan(ScanDesc desc) -> std::expected<AssetDatabase, Error>;

    [[nodiscard]] auto find(AssetId id) const -> const AssetEntry*;

    /// @brief The ID of the asset made from 'path' (relative to root 'root') and 'key' ("" for the main one).
    [[nodiscard]] auto find(std::size_t root, std::string_view path, std::string_view key = {}) const -> std::optional<AssetId>;

    /// @brief Records the parts of the file at 'path' (relative to root 'root'), as a model import assigned them. They
    ///        stay through rescans and in the index until the file's sidecar changes, which then lists them.
    /// @return ErrorCode::InvalidData if an ID is already used by another asset.
    [[nodiscard]] auto addSubAssets(std::size_t root, std::string_view path, std::span<const std::pair<std::string, AssetId>> parts)
        -> std::expected<void, Error>;

    /// @brief Adds the file at 'path' (relative to root 'root') that was written after the scan, a native file or
    ///        a foreign file with its sidecar, to the database and the index, replacing its entries if it was
    ///        already there. A foreign file without a sidecar gets one as in a scan with createSidecars.
    /// @return ErrorCode::FileNotFound if the file (or its sidecar) cannot be read, ErrorCode::InvalidData for a
    ///         file that is no asset, an ID another file has, a case-only path clash or an unreadable file.
    [[nodiscard]] auto addFile(std::size_t root, std::string_view path) -> std::expected<void, Error>;

    /// @brief Scans again with the scan's settings, picking up files changed since, and reports the sources that changed,
    ///        came or went since the last scan (or addFile, which records a file as it is then). Only changed files are
    ///        read again and the index is written only if something changed, so polling it is cheap. On failure the
    ///        database keeps its entries. Files that are no asset source are compared by their stamps in memory only
    ///        (not in the index), so the first rescan after a start reports none changed while the program was off.
    [[nodiscard]] auto rescan() -> std::expected<SourceChanges, Error>;

    /// @brief What walk needs for a rescan of this database (rescan is walkDesc, walk and apply on the calling thread).
    [[nodiscard]] auto walkDesc() const -> WalkDesc { return { m_desc.roots, m_generation }; }

    /// @brief The first half of a rescan: walks the roots and stamps their files. It reads no database and writes no
    ///        file, so it may run on any thread.
    /// @return ErrorCode::FileNotFound for a missing or unreadable root.
    [[nodiscard]] static auto walk(const WalkDesc& desc) -> std::expected<Walk, Error>;

    /// @brief The second half of a rescan: takes 'walk' into the database as rescan does (writing the sidecars a
    ///        scan with createSidecars writes, reading the files whose stamps changed) and reports the changes. A walk
    ///        whose generation is older than the database's (an addFile or addSubAssets since walkDesc, or another
    ///        rescan) may miss the database's own writes and is dropped: none, and the database is unchanged.
    /// @return The errors of scan; on failure the database keeps its entries.
    [[nodiscard]] auto apply(Walk walk) -> std::expected<std::optional<SourceChanges>, Error>;

    /// @brief Counts the changes to the database since it was scanned: each addFile, addSubAssets that added a part
    ///        and rescan that changed it bumps it.
    [[nodiscard]] auto generation() const noexcept -> std::uint64_t { return m_generation; }

    /// @brief The file of an entry on disk.
    [[nodiscard]] auto absolutePath(const AssetEntry& entry) const -> std::filesystem::path;

    [[nodiscard]] auto roots() const noexcept -> const std::vector<Root>& { return m_desc.roots; }
    [[nodiscard]] auto size() const noexcept -> std::size_t { return m_entries.size(); }

    /// @brief Entries in ID order.
    [[nodiscard]] auto entries() const noexcept -> const std::vector<AssetEntry>& { return m_entries; }

    /// @brief How many files the scan read (the rest came from the index).
    [[nodiscard]] auto filesRead() const noexcept -> std::size_t { return m_filesRead; }

private:
    // A sidecar or native file read into the database, as the index records it, with the stamp of its source (the
    // file itself for a native file), which tells a rescan whether the source changed.
    struct IndexedFile
    {
        std::size_t root{ 0 };
        std::string path; // Relative to the root
        std::int64_t modified{ 0 };
        std::uint64_t size{ 0 };
        std::vector<AssetId> entries;
        bool sourceExists{ true };
        std::int64_t sourceModified{ 0 };
        std::uint64_t sourceSize{ 0 };
        // A sidecar this scan wrote: its entries are new, whatever its stamp. One written within a tick of the clock
        // after the one it replaces has the same time and size.
        bool written{ false };
    };

    // What a scan may take from an earlier one instead of reading a file again: its stamp and entries, by root and path.
    struct CachedFile
    {
        std::int64_t modified{ 0 };
        std::uint64_t size{ 0 };
        std::vector<AssetEntry> entries;
    };
    using CachedFiles = std::map<std::pair<std::size_t, std::string>, CachedFile>;

    // A file of a root that is no asset source (see SourceChanges::files), with its stamp.
    struct OtherFile
    {
        std::size_t root{ 0 };
        std::string path; // Relative to the root
        std::int64_t modified{ 0 };
        std::uint64_t size{ 0 };
    };

    // The files of a walk as the database records them, without their entries, both sorted by root and path.
    struct Records
    {
        std::vector<IndexedFile> files;
        std::vector<OtherFile> others;
    };

    // The records of 'walk': writes the missing sidecars (createSidecars) and rejects a case-only path clash.
    [[nodiscard]] auto recordsOf(const Walk& walk) const -> std::expected<Records, Error>;
    // Takes 'records' into the database: a file whose stamp is unchanged keeps its entries, one 'index' has with its
    // stamp takes them from there, and the others are read. Returns the changes; on failure nothing changes.
    [[nodiscard]] auto take(Records records, const CachedFiles& index) -> std::expected<SourceChanges, Error>;
    [[nodiscard]] static auto record(std::size_t root, std::string relative, const std::filesystem::path& file) -> IndexedFile;
    // The changes from 'before' to 'after' (both sorted by root and path).
    [[nodiscard]] static auto diff(std::span<const IndexedFile> before, std::span<const IndexedFile> after) -> SourceChanges;
    // The files of 'after' that 'before' lacks or had with another stamp, and those of 'before' that 'after' lacks
    // (both sorted by root and path), ordered by root and path.
    [[nodiscard]] static auto diffOthers(std::span<const OtherFile> before, std::span<const OtherFile> after) -> std::vector<SourceFile>;
    auto writeIndex() const -> void;

    ScanDesc m_desc;
    std::vector<AssetEntry> m_entries; // Sorted by ID
    std::vector<IndexedFile> m_files;  // Sorted by root and path
    std::vector<OtherFile> m_others;   // Sorted by root and path
    std::size_t m_filesRead{ 0 };
    std::uint64_t m_generation{ 0 };
};

/// @brief The default importer of a foreign file by extension ("model", "texture", "environment", "audio" or "font"), or an
///        empty view for a file that is no asset source.
[[nodiscard]] auto importerFor(const std::filesystem::path& path) -> std::string_view;

/// @brief The asset type of a foreign file's main asset made by 'importer' ("model" makes a `Scene`, "font" a `Font`), or an empty
///        view for an unknown importer.
[[nodiscard]] auto typeOfImporter(std::string_view importer) -> std::string_view;

/// @brief True if 'path' has a native extension (see AssetDatabase::nativeExtensions).
[[nodiscard]] auto isNativeFile(const std::filesystem::path& path) -> bool;
}

export namespace aegis::assets::detail
{
/// @brief The first two of 'paths' that differ only in case, or none. Paths are case-sensitive on every
///        platform, so such a pair is rejected (the files cannot both exist on Windows or macOS).
[[nodiscard]] auto findCaseClash(std::span<const std::string> paths) -> std::optional<std::pair<std::string, std::string>>;
}
