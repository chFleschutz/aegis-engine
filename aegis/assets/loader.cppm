export module aegis.assets:loader;
import std;
import :defaults;
import :material;
import :static_mesh;
import aegis.assets.data;
import aegis.math;
import aegis.rhi;

export namespace aegis::assets
{
/// @brief The alpha mode and cull mode a model material draws with, its variant besides the template.
struct ModelMaterialModes
{
    AlphaMode alphaMode{ AlphaMode::Opaque };
    rhi::CullMode cullMode{ rhi::CullMode::Back };

    auto operator==(const ModelMaterialModes&) const -> bool = default;
};

/// @brief The modes 'material' draws with: its alpha mode, and no culling if it is double-sided.
[[nodiscard]] auto modelMaterialModes(const ModelMaterial& material) noexcept -> ModelMaterialModes;

/// @brief The rhi sampler a model texture with 'sampler' is sampled with: its filters, and wrapU as the address mode
///        of every axis (an rhi sampler has one). Without a mipmap filter only the base level is read (maxLod 0). A
///        nearest mag or min filter turns anisotropy off, which would otherwise blur it; linear filtering keeps the
///        default anisotropy.
[[nodiscard]] auto modelSamplerDesc(const ModelSampler& sampler) noexcept -> rhi::Sampler::Desc;

/// @brief An imported model with the CPU work of its upload done (Loader::prepare).
struct PreparedModel
{
    ModelData model;
    /// @brief Per ModelData image: an embedded image's pixels with all its mips; none for an external image and for
    ///        an embedded one that is left out.
    std::vector<std::optional<TextureData>> textures;
};

/// @brief Loads a model file into GPU objects: the CPU work (prepare), then the device work (upload).
class Loader
{
public:
    struct Desc
    {
        rhi::Device& device;
        /// @brief The file's materials become instances of its pbrTemplate (the default PBR template's
        ///        parameter names are expected; see DefaultAssets::pbrTemplate), with the alpha and cull mode
        ///        of modelMaterialModes. Primitives without a material share one new instance of
        ///        DefaultAssets::createPbrMaterial per load.
        const DefaultAssets& defaults;
        std::uint32_t framesInFlight;
        /// @brief The texture of an external image (ModelImage::uri set), the asset library's texture of the image's
        ///        own asset. None, or a null texture, leaves the image out of its materials.
        std::function<std::shared_ptr<Texture>(const ModelImage&)> externalTexture{};
    };

    Loader() = delete;

    /// @brief Imports a .gltf / .glb or .obj file (see importModel), prepares it without an import cache and uploads
    ///        its textures, meshes and materials. External images without Desc::externalTexture are read from the
    ///        model's folder, with the usage the materials imply; one that cannot be read is logged and left out.
    /// @return The model. GPU uploads are queued; they complete with the next Device::flushUploads.
    [[nodiscard]] static auto load(const Desc& desc, const std::filesystem::path& path) -> std::expected<Model, Error>;

    /// @brief The CPU work of uploading an imported model (importModel, ImportCache::loadModel): the pixels of each
    ///        embedded image with all its mips, read from 'importCache' (ImportCache::loadTexture, by the image's
    ///        encoded bytes, writing the entry if there is none) or, without one, made from the decoded pixels. An
    ///        image that cannot be decoded is logged and left out of its materials. Touches no device, so it runs
    ///        on any thread.
    [[nodiscard]] static auto prepare(ModelData model, const ImportCache* importCache) -> std::expected<PreparedModel, Error>;

    /// @brief Uploads the textures, meshes and materials of a prepared model: device work only, apart from what
    ///        Desc::externalTexture does for an external image (Loader::load's default reads its file).
    /// @return The model. GPU uploads are queued; they complete with the next Device::flushUploads.
    [[nodiscard]] static auto upload(const Desc& desc, const PreparedModel& model) -> std::expected<Model, Error>;
};
}
