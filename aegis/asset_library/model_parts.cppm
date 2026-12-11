export module aegis.asset_library:model_parts;

import std;
import aegis.assets.data;

export namespace aegis::detail
{
/// @brief What the sub-asset keys of a loaded model's parts depend on: the names of its materials and meshes, and
///        which primitives have a material of the file.
struct ModelShape
{
    struct Mesh
    {
        std::string name;
        std::vector<bool> fileMaterial; // Per primitive: whether its material is one of the file's materials
    };

    std::vector<std::string> materials; // The file's materials' names, in order
    std::vector<Mesh> meshes;
};

/// @brief The shape of an imported model: its materials' names, and per primitive whether it names one of them. A
///        loaded Model is indexed like its ModelData and gives a primitive without one the load's default material,
///        so this is the shape of the model it loads as, and its parts get the same keys.
[[nodiscard]] auto modelShape(const assets::ModelData& model) -> ModelShape;

/// @brief The sub-asset keys of a model's parts (see modelPartKeys).
struct ModelPartKeys
{
    std::vector<std::string> textures;            // The embedded images' keys, in the order of Model::textures
    std::vector<std::string> materials;           // Per material of the file
    std::vector<std::vector<std::string>> meshes; // Per mesh, per primitive
    std::optional<std::string> defaultMaterial;   // SubAssetKeys::defaultMaterial, if a primitive has no material of the file
};

/// @brief The keys AssetLibrary gives the parts of a freshly loaded model, which its sidecar maps to IDs: the embedded
///        images' non-empty keys in 'imageKeys' (assets::embeddedImageKeys, already named by 'keys'), then a key per
///        material and one per primitive of each mesh ("<mesh key>/<primitive>"), named by 'keys' in that order, and the
///        default material's key if a primitive has no material of the file.
/// @return The error of 'keys' for a name it rejects (a clash under strict names).
[[nodiscard]] auto modelPartKeys(std::span<const std::string> imageKeys, const ModelShape& shape, assets::SubAssetKeys& keys)
    -> std::expected<ModelPartKeys, assets::Error>;
}
