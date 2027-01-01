export module aegis.asset_library:model_parts;

import std;
import aegis.assets.data;
import aegis.assets.store;

export namespace aegis
{
/// @brief The sidecar of a foreign file as the library reads it, and why writing it back would lose something (empty if
///        it would not): the engine content's sidecars and those not in the exact form assets::writeSidecar gives (line
///        endings aside: comments, unknown keys, hand edits) are never written.
struct FileSidecar
{
    assets::Sidecar sidecar;
    std::string keepReason;
};
}

export namespace aegis::detail
{
/// @brief What the sub-asset keys of a loaded model's parts depend on: the names of its materials, meshes, skeletons
///        and animation clips, and which primitives have a material of the file.
struct ModelShape
{
    struct Mesh
    {
        std::string name;
        std::vector<bool> fileMaterial; // Per primitive: whether its material is one of the file's materials
    };

    std::vector<std::string> materials; // The file's materials' names, in order
    std::vector<Mesh> meshes;
    std::vector<std::string> skeletons; // The skins' names, in the order of ModelData::skeletons
    std::vector<std::string> clips;     // The animations' names, in the order of ModelData::animations
};

/// @brief The shape of an imported model: its materials', skeletons' and clips' names, and per primitive whether it names one of the materials. A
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
    std::vector<std::string> skeletons;           // Per skeleton, in the order of ModelData::skeletons
    std::vector<std::string> clips;               // Per animation clip, in the order of ModelData::animations
};

/// @brief The keys AssetLibrary gives the parts of a freshly loaded model, which its sidecar maps to IDs: the embedded
///        images' non-empty keys in 'imageKeys' (assets::embeddedImageKeys, already named by 'keys'), then a key per
///        material, one per primitive of each mesh ("<mesh key>/<primitive>"), one per skeleton and one per animation
///        clip, named by 'keys' in that order, and the default material's key if a primitive has no material of the file.
/// @return The error of 'keys' for a name it rejects (a clash under strict names).
[[nodiscard]] auto modelPartKeys(std::span<const std::string> imageKeys, const ModelShape& shape, assets::SubAssetKeys& keys)
    -> std::expected<ModelPartKeys, assets::Error>;

/// @brief Reads the sidecar of the foreign file 'entry' of 'store', to change it. It is rewritten only when it is in
///        the exact form assets::writeSidecar gives (line endings aside): comments, keys this version does not know and
///        hand edits are never lost, and an unreadable sidecar is never replaced by a fresh one. 'project' is 'store' if
///        that is the development store, else null: then nothing is ever written.
[[nodiscard]] auto readFileSidecar(const assets::AssetStore& store, const assets::ProjectStore* project, const assets::AssetEntry& entry)
    -> FileSidecar;

/// @brief Writes back the sidecar of the foreign file 'entry', which got new IDs (of parts or entities) or settings. The
///        database then reads it again, so a rescan does not take the library's own write for a change of the source. That moves the
///        database's entries: 'entry' must not be one of them.
/// @return ErrorCode::InvalidData with the keep reason of a sidecar that must stay as it is, or the errors of
///         assets::ProjectStore::writeSidecar.
[[nodiscard]] auto saveFileSidecar(assets::ProjectStore* project, const assets::AssetEntry& entry, const FileSidecar& sidecar)
    -> std::expected<void, assets::Error>;

/// @brief The IDs of a model's parts (see recordModelParts).
struct RecordedParts
{
    std::map<std::string, assets::AssetId> ids; // Every part's, by its key
    std::vector<std::string> added;             // The keys the sidecar lacked
    std::expected<void, assets::Error> saved;   // Whether the sidecar holds the added ones now (saveFileSidecar)
};

/// @brief Gives the parts 'keys' of the model file 'entry' their IDs from its sidecar 'sidecar' (readFileSidecar): a part
///        it lacks gets its derived ID, recorded in it. Then adds the parts to the database of 'project' (null for another
///        store, which has every part already), whether or not the sidecar could be saved. Needs no device. It moves the
///        database's entries: 'entry' must not be one of them.
/// @return The errors of assets::AssetDatabase::addSubAssets.
[[nodiscard]] auto recordModelParts(assets::ProjectStore* project, const assets::AssetEntry& entry, FileSidecar sidecar, const ModelPartKeys& keys)
    -> std::expected<RecordedParts, assets::Error>;
}
