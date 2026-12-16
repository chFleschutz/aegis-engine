export module aegis.assets.data:model;
import std;
import :asset_ref;
import :asset_types;
import :model_data;
import :skeleton;
import aegis.math;

// A loaded model (what aegis.assets' Loader builds and serialize::modelScene reads): plain data that names its GPU
// objects through the asset types aegis.assets.data only declares, so code without a GPU can read it.
export namespace aegis::assets
{
/// @brief One primitive of a loaded model: a mesh and the material it is drawn with.
struct ModelGpuPrimitive
{
    AssetRef<StaticMesh> mesh;
    AssetRef<Material> material; // The library gives both their IDs; the loader leaves them null
};

struct ModelGpuMesh
{
    std::string name;
    std::vector<ModelGpuPrimitive> primitives; // At least one
};

/// @brief An embedded texture of a loaded model, with the name its sub-asset key is made from.
struct ModelGpuTexture
{
    std::string name;
    std::shared_ptr<Texture> texture;
};

struct ModelGpuMaterial
{
    std::string name;
    std::shared_ptr<Material> material;
};

/// @brief A skeleton of a loaded model: its name and the ID of its Skeleton part, which loads on its own (no device).
struct ModelGpuSkeleton
{
    std::string name;
    AssetRef<Skeleton> skeleton; // The library gives it its ID; the loader leaves it null
    /// @brief The node of each of its joints (index into Model::nodes), in Skeleton::joints order
    std::vector<std::uint32_t> jointNodes;
};

/// @brief The GPU objects of one ModelData (what Loader::upload builds): meshes with their materials, indexed like
///        ModelData::meshes, and the node hierarchy. Plain shared data: instantiating a Model N times shares
///        its meshes and materials.
struct Model
{
    /// @brief The asset type's name (an asset library's AssetLoader is registered under it)
    static constexpr std::string_view assetType{ "Model" };

    std::string name;
    math::Quat rootRotation = math::Quat::identity(); // See ModelData::rootRotation
    std::optional<std::uint32_t> rootMesh;            // Index into meshes; belongs to the root itself
    std::vector<ModelGpuMesh> meshes;
    /// @brief The parts the asset library gives IDs: the file's embedded textures, in ModelData::images order (external
    ///        images are assets of their own), and its materials, indexed like ModelData::materials.
    std::vector<ModelGpuTexture> textures;
    std::vector<ModelGpuMaterial> materials;
    std::vector<ModelNode> nodes; // Depth-first preorder; node.mesh indexes meshes
    /// @brief Indexed like ModelData::skeletons, which a node's skeleton and joint index.
    std::vector<ModelGpuSkeleton> skeletons;
};
}
