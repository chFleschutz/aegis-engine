export module aegis.assets.data:importer;
import std;
import :asset_store;
import :error;
import :image_data;
import :model_data;
import :texture_data;
import aegis.core;

// The importer (GLOSSARY.md, "Importer"): what the import cache calls on a miss to turn a source file into imported
// data. Only the interface is here; its one implementation, with the decoding libraries, is aegis.assets.importers'
// assets::importer(), which the launcher hands the development store. A shipped game links none and reads its pak.

export namespace aegis::assets
{
class Importer
{
public:
    virtual ~Importer() = default;

    /// @brief Imports the .gltf / .glb / .obj file 'source', a glTF's parts in parallel on 'jobs' (null: on the
    ///        calling thread).
    /// @return ErrorCode::FileNotFound if 'source' does not exist, ErrorCode::UnsupportedFormat for another
    ///         extension, or the errors of decoding it.
    [[nodiscard]] virtual auto importModel(const std::filesystem::path& source, core::JobSystem* jobs) const
        -> std::expected<ModelData, Error> = 0;

    /// @brief The URIs of the external images of the .gltf / .glb / .obj file 'source' (ModelImage::uri, as importModel
    ///        gives them), without importing it: a glTF's JSON is read, but none of its buffers; an .obj has none.
    /// @return ErrorCode::FileNotFound if 'source' does not exist, ErrorCode::UnsupportedFormat for another extension,
    ///         or ErrorCode::DecodeFailed for JSON that cannot be parsed.
    [[nodiscard]] virtual auto modelImages(const std::filesystem::path& source) const -> std::expected<std::vector<std::string>, Error> = 0;

    /// @brief The texture of the encoded image 'encoded' (PNG, JPEG, Radiance HDR, ...) as 'import' asks for it: decoded
    ///        (RGBA32F for an environment map, else RGBA8), unless 'decoded' already holds its pixels in that format,
    ///        then given a full mip chain (an environment map keeps mip 0 only).
    /// @return ErrorCode::DecodeFailed for data that cannot be decoded, ErrorCode::InvalidArgument for an empty image.
    [[nodiscard]] virtual auto importTexture(std::span<const std::byte> encoded, const TextureImport& import, const ImageData* decoded) const
        -> std::expected<TextureData, Error> = 0;
};
}
