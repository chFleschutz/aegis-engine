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

    /// @brief Uploads the meshes, textures and materials of a prepared model (ModelUpload, whole): device work only,
    ///        apart from what Desc::externalTexture does for an external image (Loader::load's default reads its file).
    /// @return The model. GPU uploads are queued; they complete with the next Device::flushUploads.
    [[nodiscard]] static auto upload(const Desc& desc, PreparedModel model) -> std::expected<Model, Error>;
};

/// @brief The upload of a prepared model in parts, so a caller can spread it over frames (the asset library's upload
///        budget). Each step uploads one part: the images' textures first, one at a time, then the meshes (one per
///        primitive), then the materials one at a time. Loader::upload runs it whole.
class ModelUpload
{
public:
    /// @brief The upload of 'model', which it keeps; nothing is uploaded before the first step or finish.
    ModelUpload(const Loader::Desc& desc, PreparedModel model);

    /// @brief Whether no part is left: every one is uploaded, or one failed (finish returns its failure).
    [[nodiscard]] auto done() const noexcept -> bool;
    /// @brief The name of the part the next step uploads (a mesh, an image or a material), for a log line; empty when
    ///        done.
    [[nodiscard]] auto nextPart() const -> std::string;
    /// @brief Uploads the next part, if one is left. GPU uploads are queued; they complete with the next
    ///        Device::flushUploads.
    auto step() -> void;
    /// @brief Uploads the parts left and assembles the model. Call it once.
    /// @return The model, or the failure of the part that failed.
    [[nodiscard]] auto finish() -> std::expected<Model, Error>;

private:
    // A primitive of a mesh of the ModelData: one mesh part
    struct MeshPart
    {
        std::size_t mesh;
        std::size_t primitive;
    };

    [[nodiscard]] auto partCount() const noexcept -> std::size_t;
    [[nodiscard]] auto meshName(const MeshPart& part) const -> std::string;
    auto uploadMesh(const MeshPart& part) -> std::expected<void, Error>;
    auto uploadTexture(std::size_t image) -> std::expected<void, Error>;
    auto uploadMaterial(std::size_t material) -> std::expected<void, Error>;
    auto materialFor(const ModelPrimitive& primitive) -> std::expected<std::shared_ptr<Material>, Error>;
    auto assemble() -> std::expected<Model, Error>;

    Loader::Desc m_desc;
    PreparedModel m_prepared;
    std::vector<MeshPart> m_meshParts;                              // In upload order
    std::size_t m_next{ 0 };                                        // The next part: an image, then a mesh part, then a material
    std::optional<Error> m_failure;                                 // The part that failed; no part is uploaded after it
    std::vector<std::shared_ptr<Texture>> m_textures;               // Per ModelData image; null if left out
    std::vector<std::vector<std::shared_ptr<StaticMesh>>> m_meshes; // Per ModelData mesh, one per primitive
    std::vector<std::shared_ptr<Material>> m_materials;             // Per ModelData material
    std::shared_ptr<Material> m_defaultMaterial;                    // For primitives without one
};
}
