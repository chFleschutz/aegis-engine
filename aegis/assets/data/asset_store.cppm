export module aegis.assets.data:asset_store;
import std;
import :asset_database;
import :asset_id;
import :error;
import :image_data;
import :model_data;
import :texture_data;
import aegis.core;

// The asset store (docs/asset-system.md, "Finding an asset by ID"): where the asset library finds an asset by ID and
// reads its data. The development store (ProjectStore) scans the project and imports on a miss; a shipped game's store
// reads cooked assets. Both give the library the same imported data, so its loaders work with either.

export namespace aegis::assets
{
/// @brief How an image becomes a texture: with the image's encoded bytes, it makes the import cache's key.
struct TextureImport
{
    std::string_view name; // Names the image in messages
    /// @brief LDR data is color data (sRGB) or linear (see textureSrgb); mips average it accordingly.
    bool srgb{ false };
    /// @brief An environment map (`.hdr`): RGBA32F with mip 0 only, which render_passes::Ibl turns into a cube.
    bool environment{ false };
};

/// @brief An imported model file.
struct ModelLoad
{
    ModelData model;
    bool cached{ false }; // Read from the import cache; false if the file was imported
};

/// @brief An image's texture with all its mips.
struct TextureLoad
{
    TextureData texture;
    bool cached{ false }; // Read from the import cache; false if the image was decoded
};

/// @brief An audio file's bytes, for audio::decodeClip or audio::openClip.
struct AudioLoad
{
    std::vector<std::byte> bytes; // The file's bytes as they are
    bool cached{ false };         // Read from the import cache; false if the file was copied into it
};

/// @brief Where the asset library finds an asset by ID and reads its imported data: the index of every asset (its
///        entries) and the loads of each kind of data. The lookups (find, entries) are main-thread only, like the
///        library's; the loads and reads take a copy of an entry and may run on any thread (a request's job).
class AssetStore
{
public:
    /// @brief The root of the project's content (AssetEntry::root): what AssetLibrary::find looks paths up in.
    static constexpr std::size_t projectRoot{ 0 };
    /// @brief The root of the engine content (content/), named in code by assets::engine.
    static constexpr std::size_t engineRoot{ 1 };

    virtual ~AssetStore() = default;

    /// @brief The entry of 'id' (its type, key, path hint and root), or null for an unknown ID.
    [[nodiscard]] virtual auto find(AssetId id) const -> const AssetEntry* = 0;
    /// @brief The ID of the asset made from 'path' (relative to the root 'root', with '/') and 'key' ("" for the
    ///        file's main asset).
    [[nodiscard]] virtual auto find(std::size_t root, std::string_view path, std::string_view key = {}) const -> std::optional<AssetId> = 0;
    /// @brief Every entry, in ID order.
    [[nodiscard]] virtual auto entries() const -> std::span<const AssetEntry> = 0;

    /// @brief The import of the model file 'entry' (a `.gltf`, `.glb` or `.obj`), its parts imported on 'jobs' (null:
    ///        on the calling thread).
    [[nodiscard]] virtual auto loadModel(const AssetEntry& entry, core::JobSystem* jobs) const -> std::expected<ModelLoad, Error> = 0;
    /// @brief The URIs of the external images of the model file 'entry' (ModelImage::uri, as loadModel gives them in
    ///        ModelData::images), without importing it: what a model's request requests with it. Cheap enough for the
    ///        main thread: it reads no buffer or mesh.
    [[nodiscard]] virtual auto modelImages(const AssetEntry& entry) const -> std::expected<std::vector<std::string>, Error> = 0;
    /// @brief The texture of the image file 'entry' (a texture or an environment file) with 'import'.
    [[nodiscard]] virtual auto loadTexture(const AssetEntry& entry, const TextureImport& import) const -> std::expected<TextureLoad, Error> = 0;
    /// @brief The texture of an image embedded in a model, 'encoded' its encoded bytes (ModelImage::encoded) and
    ///        'decoded' the pixels an import already has (null for none).
    [[nodiscard]] virtual auto loadEmbeddedTexture(std::span<const std::byte> encoded, const TextureImport& import, const ImageData* decoded) const
        -> std::expected<TextureLoad, Error> = 0;
    /// @brief The bytes of the audio file 'entry' (a `.wav` or `.ogg`).
    [[nodiscard]] virtual auto loadAudio(const AssetEntry& entry) const -> std::expected<AudioLoad, Error> = 0;
    /// @brief The bytes of the native file 'entry' (a scene, material, material template, UI document or theme) or of
    ///        a file the engine reads as it is (a font).
    [[nodiscard]] virtual auto read(const AssetEntry& entry) const -> std::expected<std::string, Error> = 0;
    /// @brief The text of the sidecar of the foreign file 'entry' (its import settings, its parts' IDs and their
    ///        settings), or none if it has none.
    [[nodiscard]] virtual auto sidecar(const AssetEntry& entry) const -> std::optional<std::string> = 0;

protected:
    AssetStore() = default;
    AssetStore(const AssetStore&) = default;
    AssetStore(AssetStore&&) = default;
    auto operator=(const AssetStore&) -> AssetStore& = default;
    auto operator=(AssetStore&&) -> AssetStore& = default;
};
}
