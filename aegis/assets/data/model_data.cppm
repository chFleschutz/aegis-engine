export module aegis.assets.data:model_data;
import std;
import :animation_clip;
import :asset_id;
import :error;
import :image_data;
import :mesh_data;
import :sidecar;
import :skeleton;
import :texture_data;
import aegis.math;

// A model as plain data: what the importer makes of a model file (aegis.assets.importers) and the import cache keeps.
// Nothing here touches the GPU (no aegis.rhi types) or the scene registry. Loader turns a ModelData into GPU objects
// and entities.

export namespace aegis::assets
{
enum class AlphaMode
{
    Opaque,        // Alpha is ignored
    Mask,          // Fragments with alpha below ModelMaterial::alphaCutoff are discarded
    Blend,         // Straight alpha: covers what is behind by its alpha
    Additive,      // Adds its color, scaled by its alpha, to what is behind: a glow. No glTF file asks for it
    Premultiplied, // Covers what is behind by its alpha; its color already holds its alpha. No glTF file asks for it
};

/// @brief What a texture coordinate outside [0, 1] reads (a glTF sampler's wrapS / wrapT).
enum class TextureWrap
{
    Repeat,
    MirroredRepeat,
    ClampToEdge,
};

enum class TextureFilter
{
    Nearest,
    Linear,
};

/// @brief How a model's texture is sampled, as the file names it (a glTF sampler). The defaults are a texture
///        without a sampler, or a sampler that leaves a filter unset: repeat, linear filtering and linear mipmaps.
///        Loader turns it into an rhi sampler (modelSamplerDesc).
struct ModelSampler
{
    TextureWrap wrapU{ TextureWrap::Repeat }; // glTF wrapS
    TextureWrap wrapV{ TextureWrap::Repeat }; // glTF wrapT
    TextureFilter magFilter{ TextureFilter::Linear };
    TextureFilter minFilter{ TextureFilter::Linear };
    /// @brief How mip levels are blended; none reads the base level only (glTF's NEAREST and LINEAR minFilter).
    std::optional<TextureFilter> mipmapFilter{ TextureFilter::Linear };

    [[nodiscard]] friend auto operator==(const ModelSampler&, const ModelSampler&) -> bool = default;
};

/// @brief An image of a model and how its materials read its pixels. An image embedded in the file (data URI, GLB
///        chunk) is decoded and belongs to the model. An external image, one the file names by URI, is a file of
///        its own with its own Texture asset and import settings (docs/asset-system.md, "Identity"): the importer
///        records where it is and how it is used, but does not read it.
struct ModelImage
{
    std::string name;
    /// @brief The URI of an external image relative to the model file, or empty for an embedded one.
    std::string uri;
    /// @brief The usage the materials imply: color data (base color, emissive) is sRGB; normals, metal/roughness
    ///        and occlusion are linear. An embedded image is read this way unless its settings say otherwise; an
    ///        external one by its own settings (see textureSrgb).
    bool srgb{ false };
    /// @brief The sampler of the first texture of the file that reads this image (an image read through textures with
    ///        different samplers is a warning). The loader samples an embedded image's texture with it; an external
    ///        image's texture is an asset of its own and keeps its own sampler.
    ModelSampler sampler;
    /// @brief An embedded image's settings as a part of the model, from the model's sidecar (applyEmbeddedImageSettings);
    ///        defaults for an external one, which has settings of its own.
    ImportSettings settings;
    /// @brief An embedded image's pixels as the import decoded them; empty for an external one and for a model read
    ///        from the import cache, whose embedded images are texture entries of their own (ImportCache::loadTexture).
    ImageData data;
    /// @brief The encoded bytes (PNG, JPEG, ...) of an embedded image, which the import cache keeps and keys its
    ///        texture entry by; empty for an external one.
    std::vector<std::byte> encoded;
    /// @brief The Texture asset of an external image's file, set by resolveExternalImages; invalid for an embedded
    ///        image, before resolving, or if no asset has that file.
    AssetId texture;
};

/// @brief A material's PBR inputs. Images are indices into ModelData::images; none means "not set"
///        (including a texture that could not be loaded).
struct ModelMaterial
{
    std::string name;
    math::Float4 baseColor{ 1.0f }; // Linear RGBA factor
    float metallic{ 1.0f };
    float roughness{ 1.0f };
    math::Float3 emissive{ 0.0f };
    float emissiveStrength{ 1.0f }; // Times emissive and its image (KHR_materials_emissive_strength)
    std::optional<std::uint32_t> baseColorImage;
    std::optional<std::uint32_t> metalRoughnessImage;
    std::optional<std::uint32_t> normalImage;
    std::optional<std::uint32_t> occlusionImage;
    std::optional<std::uint32_t> emissiveImage;
    AlphaMode alphaMode{ AlphaMode::Opaque };
    float alphaCutoff{ 0.5f }; // Only meaningful for AlphaMode::Mask
    bool doubleSided{ false };
};

/// @brief One drawable part of a mesh.
struct ModelPrimitive
{
    MeshData mesh;
    std::optional<std::uint32_t> material; // Index into ModelData::materials; none means the default material
};

struct ModelMesh
{
    std::string name;
    std::vector<ModelPrimitive> primitives; // At least one
};

/// @brief A node of the hierarchy with its local transform.
struct ModelNode
{
    std::string name;
    math::Float3 translation{ 0.0f };
    math::Quat rotation = math::Quat::identity();
    math::Float3 scale{ 1.0f };
    std::optional<std::uint32_t> mesh;   // Index into ModelData::meshes
    std::optional<std::uint32_t> parent; // Index into ModelData::nodes; none for a root. Always lower than this node's own index.
    /// @brief Index into ModelData::skeletons of the skeleton that deforms its mesh; none for a node without a skinned mesh.
    std::optional<std::uint32_t> skeleton;
    /// @brief Index into ModelData::skeletons of the first skeleton it is a joint of; none for a node that is no joint.
    std::optional<std::uint32_t> joint;
};

/// @brief Everything a model file holds, decoded and converted to the engine's conventions (plain values,
///        no GPU state). A cacheable intermediate (see ImportCache): prepareModel prepares it and Loader::upload uploads it.
struct ModelData
{
    std::string name; // The scene's name, or the file's stem
    /// @brief Rotation of the model's root: the file's up axis to the engine's (glTF is Y-up, the engine
    ///        Z-up). Identity if the file already is.
    math::Quat rootRotation = math::Quat::identity();
    /// @brief A mesh that belongs to the root itself, for formats without a hierarchy (OBJ).
    std::optional<std::uint32_t> rootMesh;
    std::vector<ModelMesh> meshes;
    std::vector<ModelMaterial> materials;
    std::vector<ModelImage> images;
    /// @brief The nodes of one scene in depth-first preorder, so a parent precedes its children.
    std::vector<ModelNode> nodes;
    /// @brief The skeletons of the file's skins that a node's mesh is skinned with, in file order.
    std::vector<Skeleton> skeletons;
    /// @brief Per skeleton, the node of each of its joints (index into nodes), in Skeleton::joints order. A node that is a
    ///        joint of several skeletons is in each one's list.
    std::vector<std::vector<std::uint32_t>> skeletonJointNodes;
    /// @brief The file's animations, in file order. A channel names its node by name (ModelNode::name).
    std::vector<AnimationClip> animations;
    /// @brief Files besides the model file whose contents the import depends on, relative to its directory with
    ///        '/': a glTF's external buffers. The import cache hashes them into its key, so changing one reimports
    ///        the model. External images are assets of their own and not listed.
    std::vector<std::string> dependencies;
};

/// @brief An imported model with the CPU work of its upload done (prepareModel, in aegis.assets.store).
struct PreparedModel
{
    ModelData model;
    /// @brief Per ModelData image: an embedded image's pixels with all its mips; none for an external image and for
    ///        an embedded one that is left out.
    std::vector<std::optional<TextureData>> textures;
};
}
