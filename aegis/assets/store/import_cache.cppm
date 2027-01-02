export module aegis.assets.store:import_cache;
import std;
import :asset_store;
import :importer;
import aegis.assets.data;
import aegis.core;

// The import cache (docs/asset-system.md, "Import cache and cooking"): what importing a source file produced, kept
// in the project's `.aegis/cache/imported/` so a later load reads it instead of importing again. Never committed
// and safe to delete. One folder per import result, named by its key, so identical inputs share one entry whichever
// folder the file is in and whichever asset it is, and switching a file back to an earlier version finds that version's
// entry:
//
//   <key>/model.json                the model entry: its key, the files it depends on, the node tree, materials,
//                                   images, skeletons, animations and the blob of each primitive
//   <key>/mesh-<m>-<p>.mesh         the mesh blob (see :mesh_blob) of primitive p of mesh m
//   <key>/image-<i>.bin             the encoded bytes of embedded image i; an external image is an asset of its own
//                                   and only its URI is kept
//   <key>/texture.ktx2              a texture entry: the texture blob (see :texture_blob) of an image, external or
//                                   embedded
//   <key>/audio.bin                 an audio entry: the bytes of a `.wav` or `.ogg` file, unchanged (no transcoding)
//   <key>/used                      empty; its write time is when the entry was last used (see evict)
//   manifests/<source key>.json     the files the import of a source read besides the source (a glTF's buffers)
//
// The key is an XXH3-64 hash of the source and its dependencies, the import settings, the importer version, the
// platform and, for a model, the source file's name without its folder and extension, which names an OBJ's mesh: two
// identical models of different names are two entries.
// The dependencies are known only after an import, so a model's load looks up in two steps: the source key
// (the same hash without the dependencies) names the manifest, and the dependencies' contents then give the entry's
// key. A texture has no dependencies: its key is that of the image's encoded bytes and its TextureImport, so a model
// and its embedded images are entries of their own, and changing an image's settings makes that texture again only.
// An entry is written to a staging folder and renamed into place; one that exists is complete and never changes, so
// other processes never read a partly written entry.

export namespace aegis::assets
{
/// @brief The version of the model importer, part of every model's cache key: bump it when importing the same file
///        gives other data (a new vertex attribute, other meshlet limits), so every entry is made again.
inline constexpr std::uint32_t modelImporterVersion{ 8 };

/// @brief The version of the texture importer, part of every texture's cache key: bump it when the same image gives
///        other data (other mips, another format), so every texture entry is made again.
inline constexpr std::uint32_t textureImporterVersion{ 1 };

/// @brief The version of the audio importer, part of every audio entry's key: bump it when the entry holds other data
///        (a transcoded format), so every audio entry is made again.
inline constexpr std::uint32_t audioImporterVersion{ 1 };

/// @brief The platform the cache's data is made for, part of every key.
#ifdef _WIN32
inline constexpr std::string_view importPlatform{ "windows" };
#else
inline constexpr std::string_view importPlatform{ "linux" };
#endif

/// @brief What a cache key is made from.
struct ImportCacheKeyDesc
{
    std::string_view importer; // "model", "texture", "environment" or "audio"
    std::uint32_t importerVersion{ 0 };
    ImportSettings settings;
    std::string_view platform{ importPlatform };
    /// @brief The model file's stem (`cube` of `models/cube.obj`), which the import names parts by; empty, and then not
    ///        hashed, for a texture or an audio file, whose entry holds no name.
    std::string_view name;
    /// @brief The source file's bytes, then each dependency's in order (ModelData::dependencies); none for a file
    ///        that does not exist.
    std::vector<std::optional<std::span<const std::byte>>> files;
};

/// @brief The cache key: an XXH3-64 hash of every field of 'desc', so changing any of them gives another key.
[[nodiscard]] auto importCacheKey(const ImportCacheKeyDesc& desc) -> std::uint64_t;

/// @brief Reads a file of a model entry by the name the entry gives it (a mesh blob, an embedded image's file); none if
///        it cannot be read.
using ModelEntryFileReader = std::function<std::optional<std::vector<std::byte>>(std::string_view name)>;

/// @brief The files the model entry 'json' (a `model.json`) names besides itself, in order: the mesh blob of each
///        primitive, mesh by mesh, then the file of each embedded image. A pak keeps a model's blobs in this order.
///        'name' names the entry in messages.
/// @return ErrorCode::DecodeFailed if 'json' is no model entry, ErrorCode::UnsupportedFormat if it is of another
///         version.
[[nodiscard]] auto modelEntryFiles(std::span<const std::byte> json, std::string_view name) -> std::expected<std::vector<std::string>, Error>;

/// @brief The URIs of the external images of the model entry 'json' (a `model.json`), in order: ModelImage::uri of
///        those readModelEntry gives with one. 'name' names the entry in messages.
/// @return The errors of modelEntryFiles.
[[nodiscard]] auto modelEntryImages(std::span<const std::byte> json, std::string_view name) -> std::expected<std::vector<std::string>, Error>;

/// @brief The model the model entry 'json' holds, its mesh blobs and embedded images' files read with 'readFile':
///        how the import cache reads a folder's entry and a pak a model's blobs. ModelImage::encoded holds what the
///        image's file holds.
/// @return The errors of modelEntryFiles; ErrorCode::FileNotFound for a file 'readFile' cannot read, the mesh blobs'
///         read errors, or ErrorCode::InvalidData for a mesh blob of another import (another key).
[[nodiscard]] auto readModelEntry(std::span<const std::byte> json, std::string_view name, const ModelEntryFileReader& readFile)
    -> std::expected<ModelData, Error>;

class ImportCache
{
public:
    /// @param directory The cache's folder (`<project>/.aegis/cache/imported`); empty for none, which always imports.
    /// @param importer What imports a source on a miss; it outlives the cache. Null for none: a miss fails, so only
    ///        what the cache already holds can be read.
    explicit ImportCache(std::filesystem::path directory = {}, const Importer* importer = nullptr) :
        m_directory{ std::move(directory) },
        m_importer{ importer }
    {
    }

    /// @brief The model file 'source', imported with 'settings': read from the entry of its current key if there is
    ///        one, else imported (Importer::importModel) and written to that entry. An entry that cannot be read is
    ///        imported again; one that cannot be written is logged and the import is returned. An import runs its parts
    ///        on 'jobs'; the entry is written on the calling thread.
    /// @return ErrorCode::FileNotFound for a miss without an importer, or the errors of Importer::importModel.
    [[nodiscard]] auto loadModel(const std::filesystem::path& source, const ImportSettings& settings, core::JobSystem* jobs = nullptr) const
        -> std::expected<ModelLoad, Error>;

    /// @brief The texture of the encoded image 'encoded' (PNG, JPEG, Radiance HDR, ...): read from the entry of its
    ///        key if there is one, else imported (Importer::importTexture: decoded, or made from 'decoded', the pixels an
    ///        import already has, with a full mip chain; an environment map keeps mip 0 only) and written to that entry.
    ///        An entry that cannot be read is made again; one that cannot be written is logged and the texture is
    ///        returned.
    /// @return ErrorCode::FileNotFound for a miss without an importer, or the errors of Importer::importTexture.
    [[nodiscard]] auto loadTexture(std::span<const std::byte> encoded, const TextureImport& import, const ImageData* decoded = nullptr) const
        -> std::expected<TextureLoad, Error>;

    /// @brief loadTexture of the image file 'source'.
    /// @return ErrorCode::FileNotFound if 'source' does not exist, or the errors of loadTexture.
    [[nodiscard]] auto loadTextureFile(const std::filesystem::path& source, const TextureImport& import) const
        -> std::expected<TextureLoad, Error>;

    /// @brief The audio file 'source' (`.wav`, `.ogg`): read from the entry of its key if there is one, else copied
    ///        into that entry unchanged. An entry that cannot be read is copied again; one that cannot be written is
    ///        logged and the file's bytes are returned.
    /// @return ErrorCode::FileNotFound if 'source' does not exist.
    [[nodiscard]] auto loadAudioFile(const std::filesystem::path& source) const -> std::expected<AudioLoad, Error>;

    /// @brief The folder of the audio entry of the file bytes 'bytes'; it may not exist.
    [[nodiscard]] auto audioEntryDirectory(std::span<const std::byte> bytes) const -> std::filesystem::path;

    /// @brief The folder of the texture entry of 'encoded' with 'import'; it may not exist.
    [[nodiscard]] auto textureEntryDirectory(std::span<const std::byte> encoded, const TextureImport& import) const -> std::filesystem::path;

    /// @brief The texture entry of 'encoded' with 'import' as text: the blob's file, key, format, extent, mips and
    ///        layers.
    /// @return ErrorCode::FileNotFound if there is no entry for the image as it is now, or the blob's read errors.
    [[nodiscard]] auto dumpTexture(std::span<const std::byte> encoded, const TextureImport& import) const -> std::expected<std::string, Error>;

    /// @brief The cache entry of model file 'source' with 'settings' as text: the entry's header, key and
    ///        dependencies, counts and a line per primitive and embedded image. With 'partKey' only that part in
    ///        detail: for a StaticMesh key (`StaticMesh/<mesh>/<primitive>`) the primitive's mesh blob, its header,
    ///        bounds, the first vertices and meshlets; for an embedded image's key (`Texture/<name>`) its texture
    ///        entry (see dumpTexture), read with 'partSettings', the image's settings in the model's sidecar.
    /// @return ErrorCode::FileNotFound if there is no entry for the file as it is now (it has not been loaded since
    ///         it changed or the cache was cleared), ErrorCode::InvalidArgument for a key no part has, or the
    ///         entry's read errors.
    [[nodiscard]] auto dump(const std::filesystem::path& source, const ImportSettings& settings, std::string_view partKey = {},
        const ImportSettings& partSettings = {}) const -> std::expected<std::string, Error>;

    /// @brief The folder of the entry model file 'source' with 'settings' has now, found through its manifest; it
    ///        may not exist.
    /// @return ErrorCode::FileNotFound if the source or its manifest does not exist.
    [[nodiscard]] auto entryDirectory(const std::filesystem::path& source, const ImportSettings& settings) const
        -> std::expected<std::filesystem::path, Error>;

    /// @brief The files the import of model file 'source' with 'settings' read besides it, as its manifest lists them
    ///        (ModelData::dependencies). The manifest is named without them, so it still lists them once one of them
    ///        changed: what maps a changed `.bin` to its models (modelsReading).
    /// @return ErrorCode::FileNotFound if the source or its manifest does not exist (it has not been imported as it
    ///         is now, or the import failed).
    [[nodiscard]] auto dependencies(const std::filesystem::path& source, const ImportSettings& settings) const
        -> std::expected<std::vector<std::string>, Error>;

    struct EvictDesc
    {
        /// @brief Entries unused for longer are deleted.
        std::chrono::hours maxAge{ 24 * 30 };
        /// @brief Then the least recently used entries are deleted until the rest fit.
        std::uint64_t maxBytes{ 8ull << 30 };
        std::filesystem::file_time_type now{ std::filesystem::file_time_type::clock::now() };
    };

    struct EvictResult
    {
        std::size_t removed{ 0 }; // Entries deleted
        std::size_t kept{ 0 };    // Entries left, including those that could not be deleted
        std::uint64_t bytes{ 0 }; // The size of the entries left
    };

    /// @brief Deletes the entries 'desc' names, the manifests unused for its maxAge and what an interrupted write or
    ///        delete left. An entry that another process has open is skipped, never deleted in part.
    auto evict(const EvictDesc& desc) const -> EvictResult;

    /// @brief evict with the default EvictDesc: 30 days, 8 GiB.
    auto evict() const -> EvictResult;

    [[nodiscard]] auto directory() const noexcept -> const std::filesystem::path& { return m_directory; }

private:
    // The import on a miss: Importer::importModel, or ErrorCode::FileNotFound without an importer.
    [[nodiscard]] auto importModel(const std::filesystem::path& source, core::JobSystem* jobs) const -> std::expected<ModelData, Error>;

    std::filesystem::path m_directory;
    const Importer* m_importer;
};
}
