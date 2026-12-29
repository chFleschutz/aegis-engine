export module aegis.assets.store:external_images;
import std;
import :asset_database;
import :asset_store;
import aegis.assets.data;

// External images of a model (docs/asset-system.md, "Identity"): an image file a glTF names by URI is an asset of its
// own, with its own ID and import settings, which every model that uses it and every material file shares. Only
// images embedded in a model are parts of it.

export namespace aegis::assets
{
/// @brief Gives each external image of 'model', imported from the file of 'modelEntry', the ID of the Texture asset
///        its URI names (ModelImage::texture), looked up in 'store' relative to the model file's folder.
///        An image no Texture asset has is logged with aegis::log::warn and keeps no ID; its materials go without
///        it. An image whose import settings disagree with the usage the model's materials imply (a normal map
///        imported as sRGB) is logged once, naming both files; the image's own settings are used.
auto resolveExternalImages(const AssetStore& store, const AssetEntry& modelEntry, ModelData& model) -> void;

/// @brief The IDs of the Texture assets the external images of the model file 'modelEntry' name, each once, in the
///        order of its images, found as resolveExternalImages finds them but from 'store's AssetStore::modelImages,
///        without importing the file: what a model's request requests before its import runs. A URI no Texture asset
///        has is left out, and a failed modelImages gives none, both silently: the model's import reports them.
[[nodiscard]] auto externalTextures(const AssetStore& store, const AssetEntry& modelEntry) -> std::vector<AssetId>;
}

export namespace aegis::assets::detail
{
/// @brief The path, relative to the root and with '/', of the file 'uri' names relative to the model file at
///        'modelPath' (relative to the same root). None if it leaves the root or is absolute.
[[nodiscard]] auto externalImagePath(std::string_view modelPath, std::string_view uri) -> std::optional<std::string>;
}
